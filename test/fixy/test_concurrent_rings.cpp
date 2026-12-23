// What fixy/concurrent/SpscRing.h and fixy/concurrent/MpscRing.h claim,
// checked.
//
// Both rings are lock-free and single-consumer, and both make their
// correctness argument out of memory ordering rather than exclusion, so
// a single-threaded walk can only check the index arithmetic: the gates,
// the wrap, the batch clamps.  The threaded half is what checks the
// ordering claim, and it is the half that means anything under TSan.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/MpscRing.h>
#include <fixy/concurrent/SpscRing.h>
#include <fixy/os/OwnedThread.h>
#include <foundation/effects/Ctx.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace c = fixy::concurrent;

namespace {

// The tag of a snapshot of a ring and of a pop of an MPSC ring.  The test
// context holds Nondet.
constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

// ── What a cell may hold ─────────────────────────────────────────────

struct Plain {
    int value = 0;
    std::uint32_t producer = 0;
};

struct OwnsSomething {
    OwnsSomething() = default;
    ~OwnsSomething() { delete owned; }
    OwnsSomething(const OwnsSomething&) = delete;
    OwnsSomething& operator=(const OwnsSomething&) = delete;
    int* owned = nullptr;
};

static_assert(c::RingValue<int>);
static_assert(c::RingValue<Plain>);
static_assert(!c::RingValue<OwnsSomething>);

// The cells that a batch call of a ring reads or writes.  A batch push takes
// a View of the base, and a batch pop takes the ViewMut of a frame.  A write
// of one cell takes set, and a pop into each cell takes with_each, so the run
// gives no View that writes it past a call.
template <class T, std::size_t N>
class Run final {
    ::fixy::FixedArray<T, N> cells_{};

public:
    [[nodiscard]] T const& at(std::size_t position) const noexcept {
        return *cells_.get(position).expect("a position of a run is below the count of the run");
    }

    // Writes value into the cell at position.
    void set(::fixy::Index<N> position, T value) noexcept { cells_.set(position, value); }

    // The first count cells, for a push.
    [[nodiscard]] ::fixy::View<T const> first(std::size_t count) const noexcept {
        return cells_.view().window(0, count).expect("a run holds the count of a push");
    }

    // Lends each cell to body as the ViewMut of a frame, for a pop, and
    // gives the count that body gives.
    template <class Body>
    [[nodiscard]] std::size_t with_each(Body&& body) noexcept {
        auto [popped, cells] =
            ::fixy::build_fixed_array<T, N>([&body](auto run) noexcept -> std::size_t { return body(std::move(run)); });
        cells_.copy_window(0, cells.view().window(0, popped).expect("a pop fits the run"))
            .expect("the cells hold each popped value");
        return popped;
    }
};

// ── The waits of the threaded cases ──────────────────────────────────
//
// A side that finds its ring full or empty waits by WaitPolicy: a spin of
// kWaitSpinNanos, and then a park on an event count that the other side
// notifies after each of its ops (fixy/concurrent/EventCount.h).  A side
// whose peer does not run then sleeps in the kernel and runs no instruction.
// So the work of a case is the same at each load of the host, and the count
// of its instructions does not grow with the load.
constexpr std::uint32_t kWaitSpinNanos = 2000;
using WaitPolicy = c::SpinThenPark<kWaitSpinNanos>;

// The two event counts of a case, and its stop.  A consumer waits on items,
// and each producer notifies it after each push and at its end.  A producer
// waits on room, and the consumer notifies it after each pop.
//
// Stop
//   A side that finds a failure stops the case before it returns.  The stop
//   stores its cell first and then wakes each waiter of the two counts, as
//   the protocol of the event count asks.  Each wait also ends on the cell,
//   and each producer loop then ends.  So a failure never leaves the other
//   side parked, and the case ends at once with its message, not at the
//   timeout of the test preset.  A case whose consumer runs in the scope of
//   the threads holds a StopAtExit after them, so each path out of the scope
//   stops the case before the joins.
struct Waits {
    c::EventCount items{};
    c::EventCount room{};
    ::fixy::Atomic<bool> is_stopped{false};

    void stop(auto const& ctx) noexcept {
        is_stopped.store_release(true);
        items.notify_all(ctx);
        room.notify_all(ctx);
    }

    [[nodiscard]] bool should_stop() const noexcept { return is_stopped.load_acquire(); }
};

// Stops the case at the end of its scope (the stop).  The stop after the
// last item changes nothing, because each producer pushed each of its items.
class StopAtExit {
public:
    StopAtExit(::fixy::BgLoadCtx const& ctx, Waits& waits) noexcept : ctx_{ctx}, waits_{waits} {}
    StopAtExit(StopAtExit const&) = delete("one guard stops one case");
    StopAtExit& operator=(StopAtExit const&) = delete("one guard stops one case");
    ~StopAtExit() { waits_.stop(ctx_); }

private:
    ::fixy::BgLoadCtx const& ctx_;
    Waits& waits_;
};

// A push that waits for room.  push gives true when its items went in.  The
// wait ends at the first push that goes in, and then the consumer wakes.  It
// gives false when the case stopped before the push went in.
template <class Push>
[[nodiscard]] bool push_waiting(auto const& ctx, Waits& waits, Push&& push) noexcept {
    bool is_pushed = false;
    c::wait_for<WaitPolicy>(ctx, waits.room, [&push, &is_pushed, &waits]() noexcept {
        is_pushed = push();
        return is_pushed || waits.should_stop();
    });
    if (is_pushed) waits.items.notify_one(ctx);
    return is_pushed;
}

// A pop that waits for an item or for the end of the stream.  pop gives true
// when it took an item or when the stream ended.  Then each waiting producer
// wakes, because a pop of a batch can free room for each of them.  The wait
// also ends when the case stopped, and the caller reads that from the state
// of its pop.
template <class Pop>
void pop_waiting(auto const& ctx, Waits& waits, Pop&& pop) noexcept {
    c::wait_for<WaitPolicy>(ctx, waits.items, [&pop, &waits]() noexcept { return pop() || waits.should_stop(); });
    waits.room.notify_all(ctx);
}

// ── Shape ────────────────────────────────────────────────────────────

// The owner of each MPSC ring of the test.  It makes the proof of the one
// consumer of a ring (the writers of fixy/concurrent/MpscRing.h), and each
// case pops a ring on one thread.
struct MpscOwner final {
    [[nodiscard]] static constexpr ::fixy::SoleWriterProof<MpscOwner, c::MpscConsumerRole> consumer() noexcept {
        return {};
    }
};

// The owner of each SPSC ring of the test.  It makes the proof of each side
// of a ring (the proofs of fixy/concurrent/SpscRing.h), and each case runs a
// side on one thread.
struct SpscOwner final {
    template <class Ring>
    [[nodiscard]] static constexpr typename Ring::producer_proof producer() noexcept {
        return typename Ring::producer_proof{};
    }
    template <class Ring>
    [[nodiscard]] static constexpr typename Ring::consumer_proof consumer() noexcept {
        return typename Ring::consumer_proof{};
    }
};

// An SPSC ring with the position of each side, as the ends of a channel hold
// them (the positions of fixy/concurrent/SpscRing.h).  Position is the position
// of the consumer: the plain one, or the one of a consumer that defers.
template <class Ring, class Position>
struct SpscSides {
    Ring ring{};
    typename Ring::ProducerPosition producer{ring.open_producer(SpscOwner::producer<Ring>())};
    Position consumer = open_consumer_(ring);

    [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return ring.empty_approx(nondet);
    }
    [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return ring.size_approx(nondet);
    }

private:
    [[nodiscard]] static Position open_consumer_(Ring const& ring) noexcept {
        if constexpr (std::is_same_v<Position, typename Ring::ConsumerPosition>) {
            return ring.open_consumer(SpscOwner::consumer<Ring>());
        } else {
            return Position{};
        }
    }
};
template <class Ring>
using PlainSides = SpscSides<Ring, typename Ring::ConsumerPosition>;
template <class Ring>
using DeferringSides = SpscSides<Ring, typename Ring::DeferredPosition>;

// The doors of an SPSC ring of the test, each with the proof and the position of
// its side.
template <class Ring, class Position, class T>
[[nodiscard]] bool push_into(SpscSides<Ring, Position>& sides, T const& item) noexcept {
    return sides.ring.try_push_proven(SpscOwner::producer<Ring>(), sides.producer, item);
}
template <class Ring, class Position>
[[nodiscard]] auto pop_from(SpscSides<Ring, Position>& sides) noexcept {
    return sides.ring.try_pop_proven(SpscOwner::consumer<Ring>(), sides.consumer);
}
template <std::size_t Interval, class Ring, class Position>
[[nodiscard]] auto pop_deferred_from(SpscSides<Ring, Position>& sides) noexcept {
    return sides.ring.template try_pop_deferred_proven<Interval>(SpscOwner::consumer<Ring>(), sides.consumer);
}
template <class Ring, class Position>
void publish_tail_of(SpscSides<Ring, Position>& sides) noexcept {
    sides.ring.publish_tail_proven(SpscOwner::consumer<Ring>(), sides.consumer);
}
template <class Ring, class Position, class T>
[[nodiscard]] std::size_t push_batch_into(SpscSides<Ring, Position>& sides, ::fixy::View<T const> items) noexcept {
    return sides.ring.try_push_batch_proven(SpscOwner::producer<Ring>(), sides.producer, items);
}
template <class Ring, class Position, class Cells>
[[nodiscard]] std::size_t pop_batch_from(SpscSides<Ring, Position>& sides, Cells&& cells) noexcept {
    return sides.ring.try_pop_batch_proven(SpscOwner::consumer<Ring>(), sides.consumer, std::forward<Cells>(cells));
}
template <class Ring, class Position, class Cells>
[[nodiscard]] std::size_t pop_batch_deferred_from(SpscSides<Ring, Position>& sides, Cells&& cells) noexcept {
    return sides.ring.try_pop_batch_deferred_proven(SpscOwner::consumer<Ring>(), sides.consumer,
                                                    std::forward<Cells>(cells));
}

using Spsc = c::SpscRing<Plain, 8, SpscOwner>;
using Mpsc = c::MpscRing<Plain, 8, MpscOwner>;

// The address is the identity: both rings hold atomics other threads
// reach through a pointer taken once.
static_assert(!std::is_copy_constructible_v<Spsc>);
static_assert(!std::is_move_constructible_v<Spsc>);
static_assert(!std::is_copy_constructible_v<Mpsc>);
static_assert(!std::is_move_constructible_v<Mpsc>);

static_assert(Spsc::capacity() == 8);
static_assert(Spsc::channel_capacity == 8);
static_assert(Mpsc::capacity() == 8);
static_assert(std::is_same_v<typename Spsc::value_type, Plain>);

// The head and tail counters are on separate cache lines, so a push
// does not invalidate the consumer's line and a pop does not invalidate
// the producer's.  AtomicMonotonic carries that, and the ring does not
// restate it, so this line records the ring's dependence on it.
static_assert(alignof(Spsc) >= 64);
static_assert(alignof(Mpsc) >= 64);
// A cell of the spacing line takes one cache line, and a packed cell takes its
// word and its value (the spacing of the cells of fixy/concurrent/SequenceCells.h).
// A ring of many producers takes the spacing line by default.
static_assert(c::SequenceCells<std::uint64_t, 8, MpscOwner, c::CellSpacing::line>::cell_bytes == 64);
static_assert(c::SequenceCells<std::uint64_t, 8, MpscOwner, c::CellSpacing::packed>::cell_bytes == 16);
static_assert(Mpsc::cell_spacing == c::CellSpacing::line);
static_assert(alignof(::fixy::AtomicMonotonic<std::uint64_t>) >= 64);
static_assert(sizeof(::fixy::AtomicMonotonic<std::uint64_t>) >= 64);

// The SPSC count of a head and a tail that a reader loaded in that order.
// A reader on a third thread can load a tail that passed the head, and the
// unsigned difference then wraps to a value near 2^64.
static_assert(Spsc::count_between(9, 2) == 7, "seven items");
static_assert(Spsc::count_between(10, 2) == 8, "a full ring of eight");
static_assert(Spsc::count_between(7, 7) == 0, "an empty ring");
static_assert(Spsc::count_between(5, 7) == 0, "a tail that passed the head is an empty ring");
static_assert(Spsc::count_between(20, 2) == 8, "the count never passes the capacity");

// A small ring wraps after few tickets, and a wide ring holds a batch that
// spans many cache lines of cells.  Both are exercised below.
using MpscSmall = c::MpscRing<int, 4, MpscOwner>;
using MpscWide = c::MpscRing<int, 128, MpscOwner>;

[[nodiscard]] int spsc_single_threaded() {
    PlainSides<Spsc> ring{};
    if (!ring.empty_approx(kNondet) || ring.size_approx(kNondet) != 0) {
        std::fprintf(stderr, "a fresh SPSC ring did not read as empty\n");
        return 1;
    }
    if (pop_from(ring).is_some()) {
        std::fprintf(stderr, "an empty SPSC ring returned an item\n");
        return 1;
    }

    // Filling to capacity and one past it: the gate is h - t >= Capacity.
    for (int i = 0; i < 8; ++i) {
        if (!push_into(ring, Plain{i, 0})) {
            std::fprintf(stderr, "SPSC push %d was refused below capacity\n", i);
            return 1;
        }
    }
    if (push_into(ring, Plain{8, 0})) {
        std::fprintf(stderr, "SPSC accepted a push past capacity\n");
        return 1;
    }
    if (ring.size_approx(kNondet) != 8) {
        std::fprintf(stderr, "SPSC size_approx disagreed with the pushes\n");
        return 1;
    }

    // FIFO, and the ring wraps: after draining and refilling, the
    // positions are past the buffer end and the mask brings them back.
    // An empty pop gives the value -1, which no push gave.
    for (int i = 0; i < 8; ++i) {
        const Plain item = pop_from(ring).value_or(Plain{-1, 0});
        if (item.value != i) {
            std::fprintf(stderr, "SPSC pop %d came back out of order\n", i);
            return 1;
        }
    }

    // A batch that does not fit fills what it can, unlike the MPSC
    // batch, which is all or nothing.
    Run<Plain, 6> six{};
    for (::fixy::Index<6> const i : ::fixy::IndexRange<6>{})
        six.set(i, Plain{100 + static_cast<int>(i.raw()), 0});
    if (push_batch_into(ring, six.first(6)) != 6) {
        std::fprintf(stderr, "SPSC batch push did not take all six\n");
        return 1;
    }
    if (push_batch_into(ring, six.first(6)) != 2) {
        std::fprintf(stderr, "SPSC batch push did not fill the remaining two\n");
        return 1;
    }

    Run<Plain, 8> drained{};
    if (drained.with_each([&ring](auto cells) noexcept { return pop_batch_from(ring, std::move(cells)); }) != 8) {
        std::fprintf(stderr, "SPSC batch pop did not drain the ring\n");
        return 1;
    }
    if (drained.at(0).value != 100 || drained.at(5).value != 105 || drained.at(6).value != 100
        || drained.at(7).value != 101) {
        std::fprintf(stderr, "SPSC batch pop returned the wrong sequence across the wrap\n");
        return 1;
    }
    if (!ring.empty_approx(kNondet)) {
        std::fprintf(stderr, "SPSC ring did not read as empty after the drain\n");
        return 1;
    }
    return 0;
}

// Each side of the SPSC ring keeps a cache of the index of the other side
// (the caches of fixy/concurrent/SpscRing.h).  The walk below makes each
// cache stale in each direction, and each call must still give the answer of
// a fresh read: a full ring refuses, a pop frees room for the next push, an
// empty ring gives no item, and a push gives an item to the next pop.  The
// batch calls must take the count of a fresh read too.
[[nodiscard]] int spsc_caches_follow_the_other_side() {
    PlainSides<c::SpscRing<int, 4, SpscOwner>> ring{};
    const auto fail = [](fixy::TextView what) {
        fixy::report(fixy::Sink::Err, "SPSC cache: {}\n", what);
        return 1;
    };
    // The cached head is zero, and a push moves the head to one.  The pop
    // must read the head again and find the item.
    if (!push_into(ring, 10)) return fail(fixy::TextView{"a push into an empty ring was refused"});
    if (pop_from(ring).value_or(-1) != 10) return fail(fixy::TextView{"a pop missed an item behind its cache"});
    if (pop_from(ring).is_some()) return fail(fixy::TextView{"a pop of an empty ring gave an item"});

    // Fill the ring.  The cached tail is behind, so the fifth push must read
    // the tail, find no room, and refuse.
    for (int i = 0; i < 4; ++i) {
        if (!push_into(ring, 20 + i)) return fail(fixy::TextView{"a push below capacity was refused"});
    }
    if (push_into(ring, 99)) return fail(fixy::TextView{"a push into a full ring was accepted"});

    // One pop frees one cell.  The cached tail still says full, so the push
    // must read the tail again and take the cell.
    if (pop_from(ring).value_or(-1) != 20) return fail(fixy::TextView{"the first item of a full ring"});
    if (!push_into(ring, 24)) return fail(fixy::TextView{"a push after a pop did not read the tail again"});
    if (push_into(ring, 99)) return fail(fixy::TextView{"a push into a ring full again was accepted"});

    // The cached head of the consumer is behind the head by the pushes above.
    // The consumer takes each item in order across the wrap.
    for (int i = 21; i <= 24; ++i) {
        if (pop_from(ring).value_or(-1) != i) return fail(fixy::TextView{"an item came back out of order"});
    }
    if (pop_from(ring).is_some()) return fail(fixy::TextView{"a drained ring gave an item"});

    // A batch push of six into four free cells takes four, and a batch pop
    // with a cached head behind them takes all four.
    Run<int, 6> six{};
    for (::fixy::Index<6> const i : ::fixy::IndexRange<6>{})
        six.set(i, 30 + static_cast<int>(i.raw()));
    if (push_batch_into(ring, six.first(6)) != 4) return fail(fixy::TextView{"a batch push took the wrong count"});
    if (push_batch_into(ring, six.first(1)) != 0) return fail(fixy::TextView{"a batch push into a full ring"});
    Run<int, 3> three{};
    if (three.with_each([&ring](auto cells) noexcept { return pop_batch_from(ring, std::move(cells)); }) != 3
        || three.at(0) != 30 || three.at(2) != 32) {
        return fail(fixy::TextView{"a batch pop of three"});
    }
    // The cached tail says no free cell, and three are free.  A batch push
    // of three must read the tail again and take all three.
    if (push_batch_into(ring, six.first(3)) != 3) return fail(fixy::TextView{"a batch push behind a stale cache"});
    Run<int, 8> rest{};
    if (rest.with_each([&ring](auto cells) noexcept { return pop_batch_from(ring, std::move(cells)); }) != 4
        || rest.at(0) != 33 || rest.at(1) != 30 || rest.at(3) != 32) {
        return fail(fixy::TextView{"the batch pop of the rest"});
    }
    if (!ring.empty_approx(kNondet) || pop_from(ring).is_some()) return fail(fixy::TextView{"the ring is not empty"});
    return 0;
}

// The deferred pop publishes the tail at each Interval pops, and publish_tail
// publishes it at any time (the deferred tail of fixy/concurrent/SpscRing.h).
// The producer sees the free cells only after a publish, and a snapshot
// counts the deferred pops as items.  A pop with an interval of one publishes at
// once, and a deferred pop can follow it.
[[nodiscard]] int spsc_deferred_tail_follows_its_publishes() {
    constexpr std::size_t kInterval = 4;
    DeferringSides<c::SpscRing<int, 8, SpscOwner>> ring{};
    const auto fail = [](fixy::TextView what) {
        fixy::report(fixy::Sink::Err, "SPSC deferred tail: {}\n", what);
        return 1;
    };
    for (int i = 0; i < 8; ++i) {
        if (!push_into(ring, i)) return fail(fixy::TextView{"a push below capacity was refused"});
    }
    // Three deferred pops publish no tail, so the full ring refuses a push.
    for (int i = 0; i < 3; ++i) {
        if (pop_deferred_from<kInterval>(ring).value_or(-1) != i) return fail(fixy::TextView{"a deferred pop"});
    }
    if (push_into(ring, 99)) return fail(fixy::TextView{"a push saw a cell before the publish of the tail"});
    if (ring.size_approx(kNondet) != 8) return fail(fixy::TextView{"a snapshot did not count the deferred pops"});
    // The fourth pop publishes the tail, and the four cells take four pushes.
    if (pop_deferred_from<kInterval>(ring).value_or(-1) != 3) return fail(fixy::TextView{"the fourth deferred pop"});
    for (int i = 8; i < 12; ++i) {
        if (!push_into(ring, i)) return fail(fixy::TextView{"a push missed a cell of the publish at the interval"});
    }
    if (push_into(ring, 99)) return fail(fixy::TextView{"a push into a ring full again was accepted"});
    // publish_tail publishes one deferred pop, and a second call has no pop
    // to publish.
    if (pop_deferred_from<kInterval>(ring).value_or(-1) != 4) return fail(fixy::TextView{"a deferred pop"});
    publish_tail_of(ring);
    publish_tail_of(ring);
    if (!push_into(ring, 12)) return fail(fixy::TextView{"a push missed the cell of publish_tail"});
    // A pop with an interval of one after the publish, and a deferred pop after it.
    if (pop_deferred_from<1>(ring).value_or(-1) != 5) return fail(fixy::TextView{"a pop with an interval of one"});
    for (int i = 6; i < 13; ++i) {
        if (pop_deferred_from<kInterval>(ring).value_or(-1) != i) {
            return fail(fixy::TextView{"a deferred pop after a pop with an interval of one"});
        }
    }
    if (pop_deferred_from<kInterval>(ring).is_some()) return fail(fixy::TextView{"an empty ring gave an item"});
    publish_tail_of(ring);
    if (!ring.empty_approx(kNondet) || ring.size_approx(kNondet) != 0) {
        return fail(fixy::TextView{"a snapshot after publish_tail counted an item"});
    }

    // Three pops of a larger interval, and then a pop of a smaller interval:
    // the count passes the smaller interval, so that pop publishes the tail.
    for (int i = 20; i < 28; ++i) {
        if (!push_into(ring, i)) return fail(fixy::TextView{"a push below capacity was refused"});
    }
    for (int i = 20; i < 23; ++i) {
        if (pop_deferred_from<8>(ring).value_or(-1) != i) return fail(fixy::TextView{"a pop of the larger interval"});
    }
    if (push_into(ring, 99)) return fail(fixy::TextView{"a push saw a cell before the publish of the tail"});
    if (pop_deferred_from<2>(ring).value_or(-1) != 23) return fail(fixy::TextView{"a pop of the smaller interval"});
    for (int i = 0; i < 4; ++i) {
        if (!push_into(ring, 30 + i)) return fail(fixy::TextView{"a pop past its interval did not publish the tail"});
    }
    return 0;
}

// The batch pop of the deferred tail takes the items of its copy of the head
// first, and it reads the head only when that copy shows no item.  It counts
// each item as a deferred pop, so the producer sees no cell before the publish.
// A single deferred pop after a batch continues the count, and the pop that
// passes the interval publishes the cells of both.
[[nodiscard]] int spsc_deferred_batch_follows_its_publishes() {
    DeferringSides<c::SpscRing<int, 8, SpscOwner>> ring{};
    const auto fail = [](fixy::TextView what) {
        fixy::report(fixy::Sink::Err, "SPSC deferred batch: {}\n", what);
        return 1;
    };
    Run<int, 8> run{};
    const auto pop_run = [&ring, &run]() noexcept {
        return run.with_each([&ring](auto cells) noexcept { return pop_batch_deferred_from(ring, std::move(cells)); });
    };
    if (pop_run() != 0) return fail(fixy::TextView{"an empty ring gave an item"});
    for (int i = 0; i < 3; ++i) {
        if (!push_into(ring, i)) return fail(fixy::TextView{"a push below capacity was refused"});
    }
    if (pop_deferred_from<8>(ring).value_or(-1) != 0) return fail(fixy::TextView{"a deferred pop"});
    for (int i = 3; i < 8; ++i) {
        if (!push_into(ring, i)) return fail(fixy::TextView{"a push below capacity was refused"});
    }
    // The copy of the head shows two items, and the ring holds seven.
    if (pop_run() != 2 || run.at(0) != 1 || run.at(1) != 2) return fail(fixy::TextView{"the items of the copy"});
    if (pop_run() != 5 || run.at(0) != 3 || run.at(4) != 7) return fail(fixy::TextView{"the items of a new read"});
    if (pop_run() != 0) return fail(fixy::TextView{"a drained ring gave an item"});
    if (push_into(ring, 99)) return fail(fixy::TextView{"a push saw a cell before the publish of the tail"});
    publish_tail_of(ring);
    for (int i = 8; i < 16; ++i) {
        if (!push_into(ring, i)) return fail(fixy::TextView{"a push missed a cell of publish_tail"});
    }
    if (push_into(ring, 99)) return fail(fixy::TextView{"a push into a ring full again was accepted"});

    // The batch wraps at the end of the cells, and the single pop after it
    // passes the interval and publishes the four cells.
    Run<int, 3> three{};
    if (three.with_each([&ring](auto cells) noexcept { return pop_batch_deferred_from(ring, std::move(cells)); }) != 3
        || three.at(0) != 8 || three.at(2) != 10) {
        return fail(fixy::TextView{"a batch below the items of the ring"});
    }
    if (push_into(ring, 99)) return fail(fixy::TextView{"a push saw a cell before the publish of the pop"});
    if (pop_deferred_from<4>(ring).value_or(-1) != 11) return fail(fixy::TextView{"a deferred pop after a batch"});
    for (int i = 16; i < 20; ++i) {
        if (!push_into(ring, i)) return fail(fixy::TextView{"a push missed a cell of the publish at the interval"});
    }
    if (push_into(ring, 99)) return fail(fixy::TextView{"a push into a ring full again was accepted"});
    int next = 12;
    for (std::size_t count = pop_run(); count != 0; count = pop_run()) {
        for (std::size_t position = 0; position < count; ++position) {
            if (run.at(position) != next) return fail(fixy::TextView{"an item came back out of order"});
            ++next;
        }
    }
    publish_tail_of(ring);
    if (next != 20 || !ring.empty_approx(kNondet)) return fail(fixy::TextView{"the ring lost an item"});
    return 0;
}

// The pop of the consumer of a threaded SPSC case: an item, or the end of its
// one producer.  The read of the end comes before the pop, so a pop after an
// end that it read finds each item that the producer pushed.  A consumer that
// waits for an item that the ring lost thus ends at the end of the producer.
template <class Pop>
[[nodiscard]] ::fixy::Option<int> pop_or_end(auto const& ctx, Waits& waits,
                                             ::fixy::Atomic<bool> const& has_producer_ended, Pop&& pop) noexcept {
    ::fixy::Option<int> item = ::fixy::none;
    pop_waiting(ctx, waits, [&item, &has_producer_ended, &pop]() noexcept {
        bool const has_ended = has_producer_ended.load_acquire();
        item = pop();
        return item.is_some() || has_ended;
    });
    return item;
}

// Each role of the SPSC ring moves to a new thread after the last owner of
// the role ended.  The new owner opens its position from the published
// indexes, and the join of the last owner orders its last publish before that
// load.  The stream keeps its order and loses no item.  Under TSan, a cell that
// a new owner writes with no order after its last reader is a data race.
[[nodiscard]] int spsc_roles_move_between_threads() {
    constexpr int kPerTurn = 2000;
    constexpr int kTurns = 4;
    using Ring = c::SpscRing<int, 64, SpscOwner>;
    Ring ring{};
    // The door gives each body this context, and a body waits with it.
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Waits waits{};
    int next_expected = 0;
    for (int turn = 0; turn < kTurns; ++turn) {
        const int first = turn * kPerTurn;
        ::fixy::Atomic<bool> has_producer_ended{false};
        auto producer = [&ring, &waits, &has_producer_ended, first](auto const& bg) noexcept {
            Ring::ProducerPosition own = ring.open_producer(SpscOwner::producer<Ring>());
            for (int i = first; i < first + kPerTurn; ++i) {
                if (!push_waiting(bg, waits, [&ring, &own, i]() noexcept {
                        return ring.try_push_proven(SpscOwner::producer<Ring>(), own, i);
                    })) {
                    break;
                }
            }
            has_producer_ended.store_release(true);
            waits.items.notify_all(bg);
        };
        auto consumer = [&ring, &waits, &next_expected, &has_producer_ended, first](auto const& bg) noexcept {
            Ring::ConsumerPosition own = ring.open_consumer(SpscOwner::consumer<Ring>());
            while (next_expected < first + kPerTurn) {
                ::fixy::Option<int> item = pop_or_end(bg, waits, has_producer_ended, [&ring, &own]() noexcept {
                    return ring.try_pop_proven(SpscOwner::consumer<Ring>(), own);
                });
                if (std::move(item).value_or(-1) != next_expected) {
                    waits.stop(bg);
                    return;
                }
                ++next_expected;
            }
        };
        ::fixy::thread::run_joined_raw_probe(ctx, ::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                                             "the bare ring is the state under test", ::fixy::thread::ThreadOptions{},
                                             std::move(producer), std::move(consumer))
            .expect("the thread door starts the producer and the consumer of a turn");
        if (next_expected != first + kPerTurn) {
            fixy::report(fixy::Sink::Err, "SPSC lost item {} or gave it out of order after a move of the roles\n",
                         next_expected);
            return 1;
        }
    }
    return ring.empty_approx(kNondet) ? 0 : 1;
}

// One producer and one consumer of deferred pops (the deferred tail of
// fixy/concurrent/SpscRing.h).  The consumer publishes its tail before each
// wait, so the producer sees each cell that the consumer freed.  The stream
// keeps its order and loses no item.  Under TSan, a deferred publish that does
// not order the reads of the cells before the next writes is a data race.
[[nodiscard]] int spsc_deferred_two_threads() {
    constexpr int kItems = 20000;
    constexpr std::size_t kInterval = 16;
    DeferringSides<c::SpscRing<int, 64, SpscOwner>> ring{};
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Waits waits{};
    ::fixy::Atomic<bool> has_producer_ended{false};
    int next_expected = 0;
    auto producer = [&ring, &waits, &has_producer_ended](auto const& bg) noexcept {
        for (int i = 0; i < kItems; ++i) {
            if (!push_waiting(bg, waits, [&ring, i]() noexcept { return push_into(ring, i); })) break;
        }
        has_producer_ended.store_release(true);
        waits.items.notify_all(bg);
    };
    auto consumer = [&ring, &waits, &next_expected, &has_producer_ended](auto const& bg) noexcept {
        while (next_expected < kItems) {
            ::fixy::Option<int> item = pop_or_end(bg, waits, has_producer_ended, [&ring]() noexcept {
                ::fixy::Option<int> popped = pop_deferred_from<kInterval>(ring);
                if (popped.is_none()) publish_tail_of(ring);
                return popped;
            });
            if (std::move(item).value_or(-1) != next_expected) {
                waits.stop(bg);
                return;
            }
            ++next_expected;
        }
        publish_tail_of(ring);
    };
    ::fixy::thread::run_joined_raw_probe(ctx, ::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the bare ring is the state under test", ::fixy::thread::ThreadOptions{},
                                         std::move(producer), std::move(consumer))
        .expect("the thread door starts the producer and the consumer");
    if (next_expected != kItems) {
        fixy::report(fixy::Sink::Err, "SPSC deferred pops lost item {} or gave it out of order\n", next_expected);
        return 1;
    }
    return ring.empty_approx(kNondet) ? 0 : 1;
}

// The single calls and the batch calls keep the same copies of each side, so
// one ring takes each kind of call.  The walk crosses the wrap, fills the
// ring and drains it in each round.
[[nodiscard]] int spsc_single_and_batch_calls_share_one_ring() {
    PlainSides<c::SpscRing<int, 8, SpscOwner>> ring{};
    const auto fail = [](fixy::TextView what) {
        fixy::report(fixy::Sink::Err, "SPSC single and batch calls: {}\n", what);
        return 1;
    };
    int next_in = 0;
    int next_out = 0;
    for (int round = 0; round < 5; ++round) {
        for (int i = 0; i < 8; ++i) {
            if (!push_into(ring, next_in)) return fail(fixy::TextView{"a push below capacity was refused"});
            ++next_in;
        }
        if (push_into(ring, -1)) return fail(fixy::TextView{"a push into a full ring was accepted"});
        for (int i = 0; i < 8; ++i) {
            if (pop_from(ring).value_or(-1) != next_out) return fail(fixy::TextView{"an item came back out of order"});
            ++next_out;
        }
        if (pop_from(ring).is_some()) return fail(fixy::TextView{"a drained ring gave an item"});
        // A batch between the single calls keeps the copies too.
        Run<int, 3> three{};
        for (::fixy::Index<3> const i : ::fixy::IndexRange<3>{})
            three.set(i, next_in + static_cast<int>(i.raw()));
        if (push_batch_into(ring, three.first(3)) != 3) return fail(fixy::TextView{"a batch push"});
        next_in += 3;
        for (int i = 0; i < 3; ++i) {
            if (pop_from(ring).value_or(-1) != next_out) return fail(fixy::TextView{"a pop after a batch push"});
            ++next_out;
        }
    }
    return ring.empty_approx(kNondet) ? 0 : fail(fixy::TextView{"the ring is not empty at the end"});
}

// A ring of eight cells on two threads: one producer and one consumer, each
// with the proof of its side.  The small ring is full and empty often, so the
// two sides read the index of the other side often.  The stream keeps its
// order and loses no item.  Under TSan, a publish that does not release the
// cell is a data race.
[[nodiscard]] int spsc_small_ring_two_threads() {
    constexpr int kItems = 5000;
    PlainSides<c::SpscRing<int, 8, SpscOwner>> ring{};
    // The door gives each body this context, and a body waits with it.
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Waits waits{};
    ::fixy::Atomic<bool> has_producer_ended{false};
    auto producer = [&ring, &waits, &has_producer_ended](auto const& bg) noexcept {
        for (int i = 0; i < kItems; ++i) {
            if (!push_waiting(bg, waits, [&ring, i]() noexcept { return push_into(ring, i); })) break;
        }
        has_producer_ended.store_release(true);
        waits.items.notify_all(bg);
    };
    int next_expected = 0;
    auto consumer = [&ring, &waits, &next_expected, &has_producer_ended](auto const& bg) noexcept {
        while (next_expected < kItems) {
            fixy::Option<int> item =
                pop_or_end(bg, waits, has_producer_ended, [&ring]() noexcept { return pop_from(ring); });
            if (std::move(item).value_or(-1) != next_expected) {
                waits.stop(bg);
                return;
            }
            ++next_expected;
        }
    };
    ::fixy::thread::run_joined_raw_probe(ctx, ::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the bare ring is the state under test", ::fixy::thread::ThreadOptions{},
                                         std::move(producer), std::move(consumer))
        .expect("the thread door starts the producer and the consumer");
    if (next_expected != kItems) {
        fixy::report(fixy::Sink::Err, "SPSC small ring lost item {} or gave it out of order\n", next_expected);
        return 1;
    }
    return 0;
}

[[nodiscard]] int mpsc_single_threaded() {
    Mpsc ring{};
    if (!ring.empty_approx(kNondet) || ring.try_pop(MpscOwner::consumer(), kNondet).is_some()) {
        std::fprintf(stderr, "a fresh MPSC ring did not read as empty\n");
        return 1;
    }

    for (int i = 0; i < 8; ++i) {
        if (!ring.try_push(Plain{i, 0})) {
            std::fprintf(stderr, "MPSC push %d was refused below capacity\n", i);
            return 1;
        }
    }
    if (ring.try_push(Plain{8, 0})) {
        std::fprintf(stderr, "MPSC accepted a push past capacity\n");
        return 1;
    }

    for (int i = 0; i < 8; ++i) {
        const Plain item = ring.try_pop(MpscOwner::consumer(), kNondet).value_or(Plain{-1, 0});
        if (item.value != i) {
            std::fprintf(stderr, "MPSC pop %d came back out of order\n", i);
            return 1;
        }
    }

    // All or nothing: a batch larger than the free space pushes nothing.
    Run<Plain, 6> six{};
    for (::fixy::Index<6> const i : ::fixy::IndexRange<6>{})
        six.set(i, Plain{200 + static_cast<int>(i.raw()), 0});
    if (ring.try_push_batch(six.first(6)) != 6) {
        std::fprintf(stderr, "MPSC batch push did not take all six\n");
        return 1;
    }
    if (ring.try_push_batch(six.first(6)) != 0) {
        std::fprintf(stderr, "MPSC batch push partially filled where it must refuse\n");
        return 1;
    }

    // try_pop_batch clamps the request to Capacity.  Unclamped, the
    // prefix scan wraps past the buffer end, counts cells it already
    // took, and returns more items than the ring holds.  The count and
    // the empty ring below show the clamp.
    Run<Plain, 64> oversized{};
    const std::size_t taken = oversized.with_each(
        [&ring](auto cells) noexcept { return ring.try_pop_batch(MpscOwner::consumer(), kNondet, std::move(cells)); });
    if (taken != 6) {
        std::fprintf(stderr, "MPSC oversized batch pop returned %zu, not the six available\n", taken);
        return 1;
    }
    if (oversized.at(0).value != 200 || oversized.at(5).value != 205) {
        std::fprintf(stderr, "MPSC batch pop returned the wrong sequence\n");
        return 1;
    }
    if (!ring.empty_approx(kNondet) || ring.size_approx(kNondet) != 0) {
        std::fprintf(stderr, "MPSC ring did not read as empty after the clamped drain\n");
        return 1;
    }

    // The ring still accepts a push after the clamped drain.
    if (!ring.try_push(Plain{7, 0})) {
        ::fixy::report(::fixy::Sink::Err, "MPSC ring refused a push after the oversized drain\n");
        return 1;
    }
    (void)ring.try_pop(MpscOwner::consumer(), kNondet);
    return 0;
}

// A small ring fills and drains in one batch, and a wide ring drains a
// batch of 100 cells in one scan of the turn words.
[[nodiscard]] int mpsc_small_and_wide() {
    MpscSmall small{};
    for (int i = 0; i < 4; ++i) {
        if (!small.try_push(i)) return 1;
    }
    if (small.try_push(4)) return 1;
    Run<int, 4> out{};
    if (out.with_each([&small](auto cells) noexcept {
            return small.try_pop_batch(MpscOwner::consumer(), kNondet, std::move(cells));
        }) != 4
        || out.at(3) != 3)
        return 1;

    MpscWide wide{};
    Run<int, 100> items{};
    for (::fixy::Index<100> const i : ::fixy::IndexRange<100>{})
        items.set(i, static_cast<int>(i.raw()));
    if (wide.try_push_batch(items.first(100)) != 100) return 1;

    // The drain crosses many cache lines of cells.
    Run<int, 100> drained{};
    if (drained.with_each([&wide](auto cells) noexcept {
            return wide.try_pop_batch(MpscOwner::consumer(), kNondet, std::move(cells));
        })
        != 100)
        return 1;
    for (int i = 0; i < 100; ++i) {
        if (drained.at(static_cast<std::size_t>(i)) != i) {
            std::fprintf(stderr, "the wide MPSC drain broke at index %d\n", i);
            return 1;
        }
    }
    return 0;
}

// ── Each batch path at each capacity ─────────────────────────────────

// One case of the walk below.  The ring starts with both positions at
// offset.  A batch of count items goes in, the first singles items come
// out one at a time, and one batch pop drains the rest.  Then a full batch
// fills the ring again.  A tail past the head admits one more push, and a
// stale turn word gives one more item to a batch pop.
template <std::size_t Capacity, c::CellSpacing Spacing>
[[nodiscard]] int mpsc_batch_case(std::size_t offset, std::size_t count, std::size_t singles) {
    c::MpscRing<int, Capacity, MpscOwner, Spacing> ring{};
    Run<int, Capacity> items{};
    Run<int, 2 * Capacity> drained{};
    const auto fail = [&](fixy::TextView what) {
        fixy::report(fixy::Sink::Err, "MPSC ring of {}: {} (offset {}, batch {}, single pops {})\n", Capacity, what,
                     offset, count, singles);
        return 1;
    };

    if (offset > 0) {
        if (ring.try_push_batch(items.first(offset)) != offset) return fail(fixy::TextView{"offset push"});
        if (drained.with_each([&ring](auto cells) noexcept {
                return ring.try_pop_batch(MpscOwner::consumer(), kNondet, std::move(cells));
            })
            != offset)
            return fail(fixy::TextView{"offset pop"});
    }

    for (::fixy::Index<Capacity> const i : ::fixy::IndexRange<Capacity>{})
        items.set(i, static_cast<int>(i.raw()));
    if (ring.try_push_batch(items.first(count)) != count) return fail(fixy::TextView{"batch push"});
    for (std::size_t i = 0; i < singles; ++i) {
        if (ring.try_pop(MpscOwner::consumer(), kNondet).value_or(-1) != static_cast<int>(i))
            return fail(fixy::TextView{"single pop"});
    }
    const std::size_t rest = drained.with_each(
        [&ring](auto cells) noexcept { return ring.try_pop_batch(MpscOwner::consumer(), kNondet, std::move(cells)); });
    if (rest != count - singles) return fail(fixy::TextView{"the batch pop count"});
    for (std::size_t i = 0; i < rest; ++i) {
        if (drained.at(i) != static_cast<int>(singles + i)) return fail(fixy::TextView{"the batch pop order"});
    }
    if (ring.try_pop(MpscOwner::consumer(), kNondet).is_some() || ring.size_approx(kNondet) != 0
        || !ring.empty_approx(kNondet)) {
        return fail(fixy::TextView{"the drained ring"});
    }

    for (::fixy::Index<Capacity> const i : ::fixy::IndexRange<Capacity>{})
        items.set(i, static_cast<int>(Capacity + i.raw()));
    if (ring.try_push_batch(items.first(Capacity)) != Capacity) return fail(fixy::TextView{"the refill"});
    if (ring.try_push(-1)) return fail(fixy::TextView{"a push past capacity"});
    if (drained.with_each([&ring](auto cells) noexcept {
            return ring.try_pop_batch(MpscOwner::consumer(), kNondet, std::move(cells));
        })
        != Capacity) {
        return fail(fixy::TextView{"the refill drain count"});
    }
    for (std::size_t i = 0; i < Capacity; ++i) {
        if (drained.at(i) != static_cast<int>(Capacity + i)) return fail(fixy::TextView{"the refill drain order"});
    }
    return 0;
}

// A full batch publishes each cell of the ring.  The scan of try_pop_batch
// must stop at the cells of the batch and not read a cell of the next round
// as one more item.  A ring of one cell has the same turn words for each
// step of a round.  The walk starts a batch at each offset and pushes each
// batch size, so each batch path meets each wrap.
// Each batch then loses no item, one item, or each item but one to single
// pops before the batch pop.
template <std::size_t Capacity, c::CellSpacing Spacing>
[[nodiscard]] int mpsc_batch_paths_at() {
    for (std::size_t offset = 0; offset < Capacity; ++offset) {
        for (std::size_t count = 1; count <= Capacity; ++count) {
            for (std::size_t form = 0; form < 3; ++form) {
                const std::size_t singles = form == 0 ? 0 : form == 1 ? 1 : count - 1;
                if (const int rc = mpsc_batch_case<Capacity, Spacing>(offset, count, singles); rc != 0) return rc;
            }
        }
    }
    return 0;
}

// The walk of each capacity of Capacities, in their order.  It stops at the
// first case that fails, and gives its code.
template <c::CellSpacing Spacing, std::size_t... Capacities>
[[nodiscard]] int mpsc_batch_paths_each_capacity() {
    int rc = 0;
    static_cast<void>((((rc = mpsc_batch_paths_at<Capacities, Spacing>()) == 0) && ...));
    return rc;
}

// The walk runs for each spacing of the cells.  The two spacings share each
// path of the ring and differ only in the alignment of a cell.  The work of
// a walk is cubic in the capacity, so the default spacing takes each capacity
// to 128, and the packed cells take each capacity to 32.
[[nodiscard]] int mpsc_batch_paths_each_spacing() {
    if (const int rc = mpsc_batch_paths_each_capacity<c::CellSpacing::line, 1, 2, 4, 8, 16, 32, 64, 128>(); rc != 0)
        return rc;
    return mpsc_batch_paths_each_capacity<c::CellSpacing::packed, 1, 2, 4, 8, 16, 32>();
}

// ── Threaded: the ordering claim ─────────────────────────────────────

[[nodiscard]] int spsc_two_threads() {
    constexpr int kItems = 20000;
    PlainSides<c::SpscRing<int, 1024, SpscOwner>> ring{};
    ::fixy::Atomic<bool> producer_done{false};
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Waits waits{};

    int next_expected = 0;
    int received = 0;

    {
        std::jthread producer([&ring, &producer_done, &ctx, &waits] {
            for (int i = 0; i < kItems; ++i) {
                if (!push_waiting(ctx, waits, [&ring, i]() noexcept { return push_into(ring, i); })) break;
            }
            producer_done.store_release(true);
            waits.items.notify_all(ctx);
        });
        StopAtExit const stop_at_exit{ctx, waits};

        while (received < kItems) {
            ::fixy::Option<int> item = ::fixy::none;
            pop_waiting(ctx, waits, [&ring, &item, &producer_done]() noexcept {
                item = pop_from(ring);
                return item.is_some() || (producer_done.load_acquire() && ring.empty_approx(kNondet));
            });
            if (item.is_some()) {
                // FIFO is a property of the ring, not of the schedule:
                // one producer means the order is the push order.
                const int value = std::move(item).expect("the test above found an item");
                if (value != next_expected) {
                    std::fprintf(stderr, "SPSC delivered %d where %d was owed\n", value, next_expected);
                    return 1;
                }
                ++next_expected;
                ++received;
            } else {
                // The wait ended at the end of the stream.
                break;
            }
        }
    }

    if (received != kItems) {
        std::fprintf(stderr, "SPSC lost %d items\n", kItems - received);
        return 1;
    }
    return 0;
}

[[nodiscard]] int mpsc_many_producers() {
    constexpr std::uint32_t kProducers = 4;
    constexpr int kPerProducer = 4000;
    constexpr int kTotal = static_cast<int>(kProducers) * kPerProducer;

    c::MpscRing<Plain, 1024, MpscOwner> ring{};
    ::fixy::Atomic<std::uint32_t> finished{0};
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Waits waits{};

    // Per producer, the ring must preserve that producer's own order;
    // across producers it says nothing, and this test claims nothing.
    std::array<int, kProducers> last_seen{};
    for (auto& slot : last_seen)
        slot = -1;
    int received = 0;

    {
        std::vector<std::jthread> producers;
        for (std::uint32_t p = 0; p < kProducers; ++p) {
            producers.emplace_back([&ring, &finished, &ctx, &waits, p] {
                for (int i = 0; i < kPerProducer; ++i) {
                    if (!push_waiting(ctx, waits, [&ring, i, p]() noexcept { return ring.try_push(Plain{i, p}); })) {
                        break;
                    }
                }
                static_cast<void>(finished.fetch_add_acq_rel(1));
                waits.items.notify_all(ctx);
            });
        }
        StopAtExit const stop_at_exit{ctx, waits};

        while (received < kTotal) {
            ::fixy::Option<Plain> popped = ::fixy::none;
            pop_waiting(ctx, waits, [&ring, &popped, &finished]() noexcept {
                popped = ring.try_pop(MpscOwner::consumer(), kNondet);
                return popped.is_some() || (finished.load_acquire() == kProducers && ring.empty_approx(kNondet));
            });
            if (popped.is_some()) {
                const Plain item = std::move(popped).expect("the test above found an item");
                const std::size_t who = item.producer;
                if (who >= kProducers) {
                    std::fprintf(stderr, "MPSC delivered an item from producer %zu\n", who);
                    return 1;
                }
                if (item.value != last_seen[who] + 1) {
                    std::fprintf(stderr, "MPSC reordered producer %zu: saw %d after %d\n", who, item.value,
                                 last_seen[who]);
                    return 1;
                }
                last_seen[who] = item.value;
                ++received;
            } else {
                // The wait ended at the end of the stream.
                break;
            }
        }
    }

    if (received != kTotal) {
        std::fprintf(stderr, "MPSC lost %d items\n", kTotal - received);
        return 1;
    }
    for (std::uint32_t p = 0; p < kProducers; ++p) {
        if (last_seen[p] != kPerProducer - 1) {
            std::fprintf(stderr, "MPSC dropped the tail of producer %u\n", p);
            return 1;
        }
    }
    return 0;
}

// Many producers push full batches and partial batches into a ring of
// eight cells, and the consumer takes one item and then a batch, in turn.
// So a batch pop often follows a full batch and one single pop.  Each item
// carries its producer and its place in the order of that producer.  A
// stale turn word makes the batch pop give a cell a second time, and a
// later producer then writes that cell while the word still shows it.
[[nodiscard]] int mpsc_full_batches_many_producers() {
    constexpr std::size_t kCapacity = 8;
    constexpr std::size_t kPartial = 3;
    constexpr std::uint32_t kProducers = 8;
    constexpr int kRounds = 400;
    constexpr int kPerProducer = kRounds * static_cast<int>(kCapacity + kPartial);
    constexpr int kTotal = static_cast<int>(kProducers) * kPerProducer;

    c::MpscRing<Plain, kCapacity, MpscOwner> ring{};
    fixy::Atomic<std::uint32_t> finished{0};
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Waits waits{};
    Run<int, kProducers> last_seen{};
    for (::fixy::Index<kProducers> const p : ::fixy::IndexRange<kProducers>{})
        last_seen.set(p, -1);
    int received = 0;
    Run<Plain, kCapacity> drained{};

    const auto take = [&](const Plain item) {
        if (item.producer >= kProducers || item.value != last_seen.at(item.producer) + 1) {
            fixy::report(fixy::Sink::Err, "MPSC gave item {} of producer {} after item {}\n", item.value, item.producer,
                         item.producer < kProducers ? last_seen.at(item.producer) : -1);
            return false;
        }
        last_seen.set(::fixy::Index<kProducers>::check(item.producer).expect("the test above bounds the producer"),
                      item.value);
        ++received;
        return true;
    };

    {
        std::vector<std::jthread> producers;
        for (std::uint32_t p = 0; p < kProducers; ++p) {
            producers.emplace_back([&ring, &finished, &ctx, &waits, p] {
                Run<Plain, kCapacity> batch{};
                int next = 0;
                bool is_pushed = true;
                for (int round = 0; is_pushed && round < kRounds; ++round) {
                    for (std::size_t form = 0; is_pushed && form < 2; ++form) {
                        const std::size_t size = form == 0 ? kCapacity : kPartial;
                        for (std::size_t i = 0; i < size; ++i)
                            batch.set(::fixy::Index<kCapacity>::check(i).expect("a batch holds at most kCapacity"),
                                      Plain{next + static_cast<int>(i), p});
                        is_pushed = push_waiting(ctx, waits, [&ring, &batch, size]() noexcept {
                            return ring.try_push_batch(batch.first(size)) == size;
                        });
                        next += static_cast<int>(size);
                    }
                }
                static_cast<void>(finished.fetch_add_acq_rel(1));
                waits.items.notify_all(ctx);
            });
        }
        StopAtExit const stop_at_exit{ctx, waits};

        bool is_ordered = true;
        while (is_ordered && received < kTotal) {
            ::fixy::Option<Plain> single = ::fixy::none;
            std::size_t got = 0;
            // The single pop comes before the batch pop, so the order of each
            // producer runs from the single item into the batch.
            pop_waiting(ctx, waits, [&ring, &single, &got, &drained, &finished]() noexcept {
                single = ring.try_pop(MpscOwner::consumer(), kNondet);
                got = drained.with_each([&ring](auto cells) noexcept {
                    return ring.try_pop_batch(MpscOwner::consumer(), kNondet, std::move(cells));
                });
                return single.is_some() || got != 0
                    || (finished.load_acquire() == kProducers && ring.empty_approx(kNondet));
            });
            const bool has_single = single.is_some();
            if (has_single) {
                is_ordered = take(std::move(single).expect("the test above found an item"));
            }
            for (std::size_t i = 0; is_ordered && i < got; ++i)
                is_ordered = take(drained.at(i));
            // The wait ended at the end of the stream.
            if (got == 0 && !has_single) break;
        }
        // The guard stops the producers that wait for room (the stop).
        if (!is_ordered) return 1;
    }

    if (received != kTotal) {
        fixy::report(fixy::Sink::Err, "MPSC delivered {} of the {} items of the full batches\n", received, kTotal);
        return 1;
    }
    return 0;
}

// A producer reads the head and then the tail.  Between the two loads,
// other producers can push and the consumer can pop past the head that
// was read, so the head is stale and trails the tail.  The ring below
// holds more cells than a round pushes, so it is never full, and each
// refusal counts one stale head that the capacity gate read as a full
// ring.  Half the producers push single items and half push batches.
// The stale head needs many producers on the head line.  On the
// development host, a gate that read a stale head as a full ring refused
// pushes in three rounds of four with 64 producers, and almost never
// with 8.  The race is on the head, which each spacing of the cells shares,
// so the ring takes the packed cells.  Then its 2^18 cells take 4 MB and not
// 16 MB, and under tsan a round faults in a third of the pages.
namespace never_full {

constexpr std::uint32_t kProducers = 64;
constexpr std::uint64_t kPushesPerProducer = 4000;
constexpr std::size_t kBatch = 4;
constexpr std::size_t kCapacity = std::size_t{1} << 18;
using Ring = c::MpscRing<std::uint64_t, kCapacity, MpscOwner, c::CellSpacing::packed>;
constexpr int kRounds = 4;
// The pushes of a producer between two wakes of the consumer.
constexpr std::uint64_t kNotifyEvery = 64;
static_assert(kCapacity >= kProducers * kPushesPerProducer, "the ring must hold every push of a round");

}  // namespace never_full

[[nodiscard]] int mpsc_never_full_round() {
    using namespace never_full;
    ::fixy::Box<Ring> ring = ::fixy::mint_box<Ring>(::foundation::effects::testing::test().alloc);
    ::fixy::Atomic<std::uint64_t> refused{0};
    ::fixy::Atomic<std::uint64_t> accepted{0};
    ::fixy::Atomic<std::uint32_t> finished{0};
    std::uint64_t received = 0;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Waits waits{};

    // The threads share the ring in the frame of its Box, and each thread
    // joins before the frame ends.
    auto const run_round = [&refused, &accepted, &finished, &ctx, &waits, &received](Ring& shared) noexcept {
        std::array<std::jthread, kProducers> producers{};
        for (std::uint32_t p = 0; p < kProducers; ++p) {
            const bool pushes_batches = (p % 2) == 1;
            producers[p] = std::jthread([&shared, &refused, &accepted, &finished, &ctx, &waits, pushes_batches] {
                std::uint64_t taken = 0;
                std::uint64_t refusals = 0;
                // The ring is never full, so a producer never waits.  It wakes
                // the consumer after each kNotifyEvery pushes and at its end,
                // so the fence of a notify leaves the race on the head that the
                // case hunts.
                if (pushes_batches) {
                    Run<std::uint64_t, kBatch> batch{};
                    for (::fixy::Index<kBatch> const i : ::fixy::IndexRange<kBatch>{})
                        batch.set(i, i.raw() + 1);
                    for (std::uint64_t i = 0; i < kPushesPerProducer / kBatch; ++i) {
                        const std::size_t pushed = shared.try_push_batch(batch.first(kBatch));
                        taken += pushed;
                        refusals += (pushed == 0) ? 1 : 0;
                        if (i % kNotifyEvery == kNotifyEvery - 1) waits.items.notify_one(ctx);
                    }
                } else {
                    for (std::uint64_t i = 0; i < kPushesPerProducer; ++i) {
                        if (shared.try_push(i)) {
                            ++taken;
                        } else {
                            ++refusals;
                        }
                        if (i % kNotifyEvery == kNotifyEvery - 1) waits.items.notify_one(ctx);
                    }
                }
                static_cast<void>(accepted.fetch_add_acq_rel(taken));
                static_cast<void>(refused.fetch_add_acq_rel(refusals));
                static_cast<void>(finished.fetch_add_acq_rel(1));
                waits.items.notify_all(ctx);
            });
        }

        for (;;) {
            bool has_item = false;
            pop_waiting(ctx, waits, [&shared, &has_item, &finished]() noexcept {
                has_item = shared.try_pop(MpscOwner::consumer(), kNondet).is_some();
                return has_item || (finished.load_acquire() == kProducers && shared.empty_approx(kNondet));
            });
            if (!has_item) break;
            ++received;
        }
    };
    ring = ::fixy::with_mut(std::move(ring), run_round);

    if (const std::uint64_t spurious = refused.load_acquire(); spurious != 0) {
        std::fprintf(stderr, "a never-full MPSC ring refused %llu pushes: a stale head passed for a full ring\n",
                     static_cast<unsigned long long>(spurious));
        return 1;
    }
    if (received != accepted.load_acquire()) {
        std::fprintf(stderr, "MPSC delivered %llu items of the %llu it accepted\n",
                     static_cast<unsigned long long>(received),
                     static_cast<unsigned long long>(accepted.load_acquire()));
        return 1;
    }
    return 0;
}

[[nodiscard]] int mpsc_never_full_ring_refuses_nothing() {
    for (int round = 0; round < never_full::kRounds; ++round) {
        if (const int rc = mpsc_never_full_round(); rc != 0) return rc;
    }
    return 0;
}

}  // namespace

int main() {
    if (const int rc = spsc_single_threaded(); rc != 0) return rc;
    if (const int rc = spsc_caches_follow_the_other_side(); rc != 0) return rc;
    if (const int rc = spsc_deferred_tail_follows_its_publishes(); rc != 0) return rc;
    if (const int rc = spsc_deferred_batch_follows_its_publishes(); rc != 0) return rc;
    if (const int rc = spsc_roles_move_between_threads(); rc != 0) return rc;
    if (const int rc = spsc_deferred_two_threads(); rc != 0) return rc;
    if (const int rc = spsc_single_and_batch_calls_share_one_ring(); rc != 0) return rc;
    if (const int rc = spsc_small_ring_two_threads(); rc != 0) return rc;
    if (const int rc = mpsc_single_threaded(); rc != 0) return rc;
    if (const int rc = mpsc_small_and_wide(); rc != 0) return rc;
    if (const int rc = mpsc_batch_paths_each_spacing(); rc != 0) return rc;
    if (const int rc = spsc_two_threads(); rc != 0) return rc;
    if (const int rc = mpsc_many_producers(); rc != 0) return rc;
    if (const int rc = mpsc_full_batches_many_producers(); rc != 0) return rc;
    if (const int rc = mpsc_never_full_ring_refuses_nothing(); rc != 0) return rc;
    return 0;
}
