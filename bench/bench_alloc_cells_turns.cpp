// The cells of threads that go on with their work after a free of all blocks
// (bench_alloc_cells_table.h, phase_work and mix_work).
//
// Turns
//   The threads give all blocks of a first work back and go on with small work, and
//   the program reads the memory that stays.  Such a value depends on the order of the
//   threads and on the time.  So the program fixes the two:
//     - One thread runs at a time.  The workers and one driver take turns in a fixed
//       order, and each other thread sleeps
//     - The clock of the process is a planted one (fixy/os/ClockPlant.h).  Only the
//       driver moves it, by kSliceMilliseconds in each round of the turns.  So ten
//       seconds take no time, and a cell never waits for them
//   The first work has stages.  In each stage each worker does one part: it takes the
//   blocks of a phase, gives them back, or turns some blocks of the mix over.  So the
//   blocks of all workers stand together at the peak.
//   Then each worker keeps kSmallHeld small blocks, gives the oldest one back and takes
//   a new one, kPairsOfSlice times in each slice.  That is a rate of 1,000 for each
//   second and thread.  The driver runs the purger of the host when a step is due, as
//   the background thread of the product does.
//
// Start
//   The threads start, make their tables and touch their stacks before the base.  A
//   thread also maps memory at its start.  So the next thread starts only after the
//   first turn of the one before it, which is empty.  Threads that start side by side
//   get other addresses in each run, and then a table of the allocator can take one
//   page more.
//
// Value
//   The value is a count of the bytes of this order of the work.  A program whose
//   threads run at the same time can hold more or less, so do not compare the value
//   with one of the real clock.  The cell has no count of its system calls, because a
//   wait for a turn makes one or none.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/ClockPlant.h>
#include <fixy/os/Futex.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/AlignedBytes.h>
#include <foundation/Transfer.h>
#include <foundation/core/TypeParts.h>
#include <foundation/os/Vdso.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_alloc_cells_process.h"
#include "bench_alloc_cells_table.h"
#include "bench_harness.h"

namespace alloc_cells {

namespace {

// ── Clock and turns ────────────────────────────────────────────────────

// The planted time of CLOCK_MONOTONIC in nanoseconds.  Only the driver moves it,
// and each reader reads it in its own turn.  A clock never starts at 0.
constexpr std::uint64_t kNanosecondsOfSecond = 1000000000;
constinit ::fixy::Atomic<std::uint64_t> planted_nanoseconds{1000 * kNanosecondsOfSecond};

// The time that a read of the planted clock gives.
[[nodiscard]] os::KernelTimespec planted_time() noexcept {
    std::uint64_t const now = planted_nanoseconds.load_acquire();
    return os::KernelTimespec{::fixy::narrow<std::int64_t>(now / kNanosecondsOfSecond).expect("a small time"),
                              ::fixy::narrow<std::int64_t>(now % kNanosecondsOfSecond).expect("a small time")};
}

// The word of the turns of some threads.  A thread runs only in its own turn, so each
// write of a turn is there for the thread of the next one.
class Turns final {
public:
    explicit Turns(std::uint32_t threads) noexcept : threads_{threads} {}

    // Waits until the turn of the thread with the number mine starts.
    void wait_for(std::uint32_t mine) noexcept {
        for (std::uint32_t now = turn_.load_acquire(); now != mine; now = turn_.load_acquire())
            static_cast<void>(::fixy::futex::wait(kCtx, turn_, now).expect("a thread can sleep until its turn"));
    }
    void end(std::uint32_t mine) noexcept {
        turn_.store_release((mine + 1) % threads_);
        static_cast<void>(::fixy::futex::wake_all(kCtx, turn_).expect("a thread can wake the others"));
    }

private:
    ::fixy::futex::FutexWord turn_{0};
    std::uint32_t const threads_;
};

// ── Shared work ────────────────────────────────────────────────────────

// The blocks of all workers and the readings of the process.
class TurnMeter final {
public:
    // Takes the base.  The program reads two times, so the second reading touches no page
    // for the first time.
    void start() noexcept {
        static_cast<void>(read_process());
        base_ = read_process();
        most_ = base_;
    }

    // One written block.  The barrier keeps the write also where nothing reads the block.
    [[nodiscard]] Block take(std::size_t bytes) noexcept {
        live_ += bytes;
        live_peak_ = ::fixy::max(live_peak_, live_);
        Block written = ::foundation::mint_aligned_bytes(kCtx.cap().alloc, block_bytes(bytes)).fill(std::uint8_t{1});
        bench::clobber_memory();
        return written;
    }
    void give(Block block) noexcept {
        live_ -= block.size();
        Block const ended{std::move(block)};
    }

    // Reads the process, and gives the memory that it holds more than at the base.  Each
    // byte of each live block has its write, so the resident memory holds them all.
    [[nodiscard]] std::uint64_t read_held() noexcept {
        Reading const now = read_process();
        if (now.resident < live_)
            ::fixy::fatal("the kernel gives {} resident bytes, and {} written bytes are live", now.resident, live_);
        most_ = most_of(most_, now);
        return ::fixy::saturating_sub(now.resident, base_.resident);
    }

    // The largest readings after the last give.  A cell whose live bytes are not the total
    // of its name ends the bench.
    [[nodiscard]] TurnCounts finish(ByteCount total) noexcept {
        if (live_ != 0 || live_peak_ != total.raw())
            ::fixy::fatal("a cell of {} bytes had {} live bytes at its peak and {} at its end", total.raw(), live_peak_,
                          live_);
        static_cast<void>(read_held());
        return TurnCounts{.peak = most_.resident - base_.resident,
                          .mapped_peak = most_.mapped - base_.mapped,
                          .live_peak = live_peak_,
                          .faults = most_.faults - base_.faults,
                          .mappings = most_.mappings - base_.mappings};
    }

private:
    Reading base_{};
    Reading most_{};
    std::uint64_t live_ = 0;
    std::uint64_t live_peak_ = 0;
};

// The state of a cell that the thread of the present turn reads and writes.
struct TurnState final {
    TurnMeter meter{};
    bool is_over = false;
};

// The work that the threads of a cell share.  One word gives the turns in a fixed
// order, so one thread at a time has a Turn, and only a Turn opens the state.
class[[= ::foundation::transfer::synchronized{}]][[= ::foundation::core::synchronized_by_proof{}]] SharedWork final {
public:
    explicit SharedWork(Cell const& of) noexcept : cell_{of}, turns_{of.threads + 1U} {}

    // The turn of one thread, from enter() to the end of the object.
    class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] Turn final {
    public:
        Turn(Turn const&) = delete("one thread has the turn, and one object ends it");
        Turn& operator=(Turn const&) = delete("one thread has the turn, and one object ends it");
        ~Turn() { turns_.end(mine_); }

    private:
        friend class SharedWork;

        Turn(Turns& turns, std::uint32_t mine) noexcept : turns_{turns}, mine_{mine} { turns.wait_for(mine); }

        Turns& turns_;
        std::uint32_t const mine_;
    };

    [[nodiscard]] Cell const& cell() const noexcept { return cell_; }

    // Waits for the next turn of the thread with the number mine.  A claim door: the
    // word of the turns names one thread at a time.
    [[nodiscard]] Turn enter(std::uint32_t mine) noexcept { return Turn{turns_, mine}; }

    template <class Body>
    void with_state(Turn const& /*turn*/, Body const& body) noexcept {
        body(state_);
    }

    void wait_for_turn_of(std::uint32_t next) const noexcept { turns_.wait_for(next); }

private:
    Cell const cell_;
    // Two threads can wait on the word of the turns at the same time, also through const.
    mutable Turns turns_;
    TurnState state_{};
};

// Runs a body in the next turn of the thread with the number mine.
template <class Body>
void run_turn(SharedWork& shared, std::uint32_t mine, Body const& body) noexcept {
    SharedWork::Turn const turn = shared.enter(mine);
    shared.with_state(turn, body);
}

// ── Workers ────────────────────────────────────────────────────────────

// The small work of a worker: the blocks that it keeps, the time of a slice, and
// the gives and takes of a slice, 1,000 for each second.
constexpr std::size_t kSmallHeld = 64;
constexpr std::uint64_t kSliceMilliseconds = 10;
constexpr std::uint64_t kPairsOfSlice = 1000 * kSliceMilliseconds / 1000;
constexpr std::uint64_t kWorkMilliseconds = 10000;

// The phases of phase_work, and the blocks that each worker of mix_work turns over in
// each part of its turn over.
constexpr std::size_t kPhases = 4;
constexpr std::size_t kMixParts = 16;
constexpr std::size_t kMixRoundsOfPart = 64;

// The stages of the first work: the takes and the gives of each phase, or the fill,
// the parts of the turn over and the end of a mix.
[[nodiscard]] std::size_t stages_of(Cell const& cell) noexcept {
    return cell.pattern == Pattern::mix_work ? 2 + kMixParts : 2 * kPhases;
}

// The blocks that a worker keeps, in rows of the largest slot (kRowsOfTable).  A row is a
// block of the allocator that stands from before the base to the end of the worker.
class WorkerSlots final {
public:
    WorkerSlots() noexcept {
        for (RowIndex const row : ::fixy::IndexRange<kRowsOfTable>{})
            rows_.set(row, make_row_());
    }

    void keep(std::size_t position, Block block) noexcept {
        if (exchange_(position, ::fixy::some(std::move(block))).is_some())
            ::fixy::fatal("a worker keeps a block only in an empty slot");
    }
    [[nodiscard]] Block release(std::size_t position) noexcept {
        return exchange_(position, ::fixy::Option<Block>{}).expect("a worker gives only a block that it holds");
    }

private:
    using Slots = ::fixy::HeapArray<::fixy::Option<Block>>;
    using Row = ::fixy::Option<Slots>;

    static constexpr std::size_t kRowSlots = kMostHeld / kRowsOfTable;
    using RowIndex = ::fixy::Index<kRowsOfTable>;

    [[nodiscard]] static Row make_row_() noexcept {
        return Row::some(::fixy::mint_heap_array_with<::fixy::Option<Block>>(
            kCtx.cap().alloc,
            ::fixy::HeapCount<::fixy::Option<Block>>::expect_fits(kRowSlots, "a row of the table of the held blocks"),
            [](std::size_t) noexcept { return ::fixy::Option<Block>{}; }));
    }

    // Puts a block into the slot, and gives the block that the slot held.  The row leaves
    // the table for the exchange, because an array lends no element that a body writes.
    [[nodiscard]] ::fixy::Option<Block> exchange_(std::size_t position, ::fixy::Option<Block> block) noexcept {
        RowIndex const index = RowIndex::check(position / kRowSlots).expect("a cell holds at most kMostHeld blocks");
        Slots slots = rows_.exchange(index, Row{}).expect("each row stands in the table between two exchanges");
        ::fixy::Option<Block> before = slots.exchange(position % kRowSlots, std::move(block));
        rows_.set(index, Row::some(std::move(slots)));
        return before;
    }

    ::fixy::FixedArray<Row, kRowsOfTable> rows_{};
};

// The slots of a worker, and the takes and the gives of its turn.
struct WorkerPlace final {
    TurnMeter& meter;
    WorkerSlots& slots;

    [[nodiscard]] Block take(std::size_t bytes) const noexcept { return meter.take(bytes); }
    void keep(std::size_t position, Block block) const noexcept { slots.keep(position, std::move(block)); }
    [[nodiscard]] Block release(std::size_t position) const noexcept { return slots.release(position); }
    void give(Block block) const noexcept { meter.give(std::move(block)); }
};

// The work of one worker, whose number is mine.  Each function is one turn of it.
class Worker final {
public:
    Worker(Cell const& cell, std::uint32_t mine) noexcept
        : pattern_{cell.pattern},
          size_{cell.size.raw()},
          share_{cell.total.raw() / cell.threads},
          mix_{share_, mine},
          small_draws_{kSmallKey + mine} {}

    void run_stage(TurnMeter& meter, std::size_t stage, std::size_t stages) noexcept {
        WorkerPlace const place{meter, slots_};
        if (pattern_ == Pattern::phase_work) return run_half_phase_(place, stage % 2 == 0);
        if (stage == 0) return mix_.fill(place);
        if (stage + 1 == stages) return mix_.empty(place);
        for (std::size_t round = 0; round < kMixRoundsOfPart; ++round)
            mix_.turn_over(place);
    }

    void start_small_work(TurnMeter& meter) noexcept {
        for (std::size_t position = 0; position < kSmallHeld; ++position)
            slots_.keep(position, meter.take(next_small_size_()));
    }

    void run_small_work(TurnMeter& meter) noexcept {
        for (std::uint64_t pair = 0; pair < kPairsOfSlice; ++pair) {
            meter.give(slots_.release(oldest_));
            slots_.keep(oldest_, meter.take(next_small_size_()));
            oldest_ = (oldest_ + 1) % kSmallHeld;
        }
    }

    void end_small_work(TurnMeter& meter) noexcept {
        for (std::size_t position = 0; position < kSmallHeld; ++position)
            meter.give(slots_.release(position));
    }

private:
    // The key of the draws of the small blocks of worker 0.
    static constexpr std::uint64_t kSmallKey = 1000;

    // From 64 bytes to one byte less than 64 KiB.
    [[nodiscard]] std::size_t next_small_size_() noexcept { return small_draws_.next_size<10>(); }

    void run_half_phase_(WorkerPlace const& place, bool takes) noexcept {
        for (std::size_t position = 0; position < share_ / size_; ++position) {
            if (takes) {
                place.keep(position, place.take(size_));
            } else {
                place.give(place.release(position));
            }
        }
    }

    Pattern pattern_ = Pattern::phase_work;
    std::size_t size_ = 0;
    std::size_t share_ = 0;
    WorkerSlots slots_{};
    MixedBlocks mix_;
    Draws small_draws_;
    std::size_t oldest_ = 0;
};

// Writes more of the stack of the calling thread than its work reaches, so the
// work touches no page of the stack for the first time.
[[gnu::noinline]] void touch_stack() noexcept {
    ::fixy::FixedArray<std::uint8_t, 64 * kKibibyte> bytes{};
    bytes.fill(1);
    bench::do_not_optimize(bytes);
}

// The thread of a worker.  After its last give it waits for one more turn, so the
// last reading of the driver sees each thread.
void run_worker(SharedWork& shared, std::uint32_t mine) noexcept {
    touch_stack();
    static_cast<void>(shared.enter(mine));
    // The tables of the worker come in its second turn.
    Worker worker = [&shared, mine]() noexcept {
        SharedWork::Turn const turn = shared.enter(mine);
        return Worker{shared.cell(), mine};
    }();
    std::size_t const stages = stages_of(shared.cell());
    for (std::size_t stage = 0; stage < stages; ++stage)
        run_turn(shared, mine, [&](TurnState& state) noexcept { worker.run_stage(state.meter, stage, stages); });
    bool is_first = true;
    for (bool is_over = false; !is_over;) {
        run_turn(shared, mine, [&](TurnState& state) noexcept {
            is_over = state.is_over;
            if (is_over) return worker.end_small_work(state.meter);
            if (is_first) worker.start_small_work(state.meter);
            is_first = false;
            worker.run_small_work(state.meter);
        });
    }
    static_cast<void>(shared.enter(mine));
}

// ── Driver ─────────────────────────────────────────────────────────────

// Runs each step of the purger that is due at the planted time.
void purge_due_steps(::fixy::pages::HostChunkPurger& purger) noexcept {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(kCtx);
    while (true) {
        ::fixy::pages::MonotonicReading const now =
            clock.read(kCtx.cap().nondet).expect("the planted clock gives each reading");
        static_cast<void>(purger.purge(kCtx, now));
        if (purger.time_to_next_step(now).raw() != 0) return;
    }
}

// The thread of the driver, whose turn is the last one of each round.  It takes the
// base, reads the process, purges, and moves the clock.
[[nodiscard]] TurnCounts run_driver(SharedWork& shared, ::fixy::pages::HostChunkPurger& purger) noexcept {
    touch_stack();
    std::uint32_t const mine = shared.cell().threads;
    static_cast<void>(shared.enter(mine));
    run_turn(shared, mine, [](TurnState& state) noexcept { state.meter.start(); });
    TurnCounts held{};
    for (std::size_t stage = 0; stage < stages_of(shared.cell()); ++stage)
        run_turn(shared, mine, [&held](TurnState& state) noexcept { held.held_0s = state.meter.read_held(); });
    for (std::uint64_t passed = 0; passed <= kWorkMilliseconds; passed += kSliceMilliseconds) {
        run_turn(shared, mine, [&](TurnState& state) noexcept {
            purge_due_steps(purger);
            if (passed == 1000) held.held_1s = state.meter.read_held();
            if (passed == 5000) held.held_5s = state.meter.read_held();
            if (passed == kWorkMilliseconds) held.held_10s = state.meter.read_held();
            planted_nanoseconds.store_release(planted_nanoseconds.load_acquire()
                                              + kSliceMilliseconds * (kNanosecondsOfSecond / 1000));
            state.is_over = passed == kWorkMilliseconds;
        });
    }
    TurnCounts counts{};
    run_turn(shared, mine, [&](TurnState& state) noexcept { counts = state.meter.finish(shared.cell().total); });
    counts.held_0s = held.held_0s;
    counts.held_1s = held.held_1s;
    counts.held_5s = held.held_5s;
    counts.held_10s = held.held_10s;
    return counts;
}

// Starts the workers from the number Number on, and runs the driver on the calling
// thread.  The start of a worker ends with its first turn, and only then the next
// one starts (the start).
template <std::uint32_t Number, std::uint32_t Count>
[[nodiscard]] TurnCounts run_from_worker(SharedWork& shared, ::fixy::pages::HostChunkPurger& purger) noexcept {
    if constexpr (Number == Count) {
        return run_driver(shared, purger);
    } else {
        TurnCounts counts{};
        static_cast<void>(::fixy::thread::run_beside(
                              ::fixy::BgLoadCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                              [&shared]() noexcept { run_worker(shared, Number); },
                              [&shared, &purger, &counts]() noexcept {
                                  shared.wait_for_turn_of(Number + 1);
                                  counts = run_from_worker<Number + 1, Count>(shared, purger);
                              })
                              .expect("the host starts the threads of a cell"));
        return counts;
    }
}

}  // namespace

TurnCounts run_in_turns(Cell const& cell) noexcept {
    // The purger is a block of the allocator, so it stands from before the threads.
    ::fixy::Box<::fixy::pages::HostChunkPurger> purger =
        ::fixy::pages::mint_host_chunk_purger(kCtx, ::fixy::pages::kHostChunkDecay)
            .expect("no other purger of the host lives in the program");
    SharedWork shared{cell};
    ::fixy::Option<os::VdsoClockFunction> const before =
        ::fixy::time::plant_clock(kCtx, ::fixy::some(&::fixy::time::read_planted_clock<&planted_time>));
    if (cell.threads != 1 && cell.threads != 8) ::fixy::fatal("the program has no form for {} threads", cell.threads);
    TurnCounts const counts =
        cell.threads == 1 ? run_from_worker<0, 1>(shared, *purger) : run_from_worker<0, 8>(shared, *purger);
    static_cast<void>(::fixy::time::plant_clock(kCtx, before));
    return counts;
}

}  // namespace alloc_cells
