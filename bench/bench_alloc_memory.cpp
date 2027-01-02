// The memory of a program with the allocator of the base, and with four reference
// allocators: how much more than the live data it holds, and how fast free memory goes
// back to the kernel.
//
//   bench_alloc_memory [--list]
//                    one line of JSON for each cell: its name, its family, the
//                    condition of its host, its expected seconds, the most memory that
//                    it takes and its threads
//   bench_alloc_memory --cell NAME --counts
//                    runs one cell and prints one line of JSON.  It starts itself for
//                    the fresh frames, and then for the work
//   bench_alloc_memory --frames MIB
//                    takes fresh frames, and prints the bytes that came in huge pages
//   bench_alloc_memory --work NAME
//                    does the work of a cell, and prints its readings
//
// `loop beside` runs each cell some times and keeps the rows (assay.loop.beside).
//
// Name of a cell
//   WORK/SIZES/MIB/THREADS/ALLOCATOR, such as works/small/512MiB/8t/mimalloc.
//
//   WORK
//     churn    each thread fills its share with blocks.  Then it replaces a drawn block,
//              kReplacements times for each block of its share.  The cell ends there
//     works    each thread fills its share and gives each block back, in a random order.
//              Then all threads together hold kWorkingSet of new blocks, and each thread
//              goes on to replace them, at a fixed rate
//     sleeps   as works, but each thread sleeps after its last give
//   SIZES
//     small    16 to 1,008 bytes, each multiple of 16 equally often
//     medium   16 bytes to 16 KiB, each doubling equally often
//     large    64 KiB to 8 MiB, each doubling equally often
//   ALLOCATOR
//     ours-helper   the base with its memory helper, as a program of the product has it
//     ours          the base with no helper.  No thread of it purges
//     mimalloc, jemalloc, snmalloc and glibc
//                   each one with the settings that it has with no word from its user
//     jemalloc-bg   jemalloc with its background threads, which its user must turn on
//   The program has the cells of a reference only when its build holds the source of it.
//
// Values
//   Each value is a count of bytes, and a smaller one is better in each field but live.
//     live           the bytes of the blocks that stand, as the program asked for them
//     full           the memory while each of these blocks stands, after the churn
//     full_huge      the part of it in huge pages
//     peak           the most memory at any time up to the last give.  A program can hold
//                    more in its churn than after it, as jemalloc does with large blocks
//     held_0s        the memory after the last give, before a thread does more
//     held_1s, held_5s and held_30s
//                    the memory so many seconds after the last give.  A program that works
//                    then also holds its kWorkingSet
//     full_offered and offered_30s
//                    the part of full and of held_30s that the allocator offered to the
//                    kernel with MADV_FREE.  The kernel takes such a page when the host
//                    needs memory.  So a busy host makes held_30s smaller, and a quiet one
//                    does not
//   The memory is the anonymous memory of the process, its private pages of hugetlb and
//   its swap, less the same sum before the first block.  The threads, their slots and the
//   frames of their stacks are in that first sum.  Each byte of each block is written.
//   The kernel counts the most resident memory of a process itself (VmHWM of its status).
//   So peak is full and the growth from the resident memory of that moment to this count
//   after the last give.  It needs no reading beside the work, which would hold the
//   threads up.
//
// Draws
//   Each run draws the same sizes and the same places, and only the order of the threads
//   differs.  So the range over some runs shows the host and not the draws.  A thread has
//   about 150 large blocks, and for them the draws matter: with two sets of draws, the
//   memory of a churn of large blocks above the live ones was 57 and 50 % of them for ours,
//   and 38 and 33 % for glibc.  For small and medium blocks it moved by at most 0.8 points.
//
// Fresh frames
//   Before the work, a process of its own takes more memory than the cell needs, in huge
//   pages, writes each page of it and ends.  Then the kernel has whole blocks of frames
//   for the cell.  The group `frames` of the line gives what it asked for and what came
//   in huge pages.  With a small share, the memory of the host is in pieces, and a cell
//   that wants huge pages gets fewer.
//
// Host
//   The cell stays on the CPUs and on the memory of the node where it starts.  It needs no
//   quiet core, because no value is a time.  But the seconds after a give are real ones,
//   so a host with no free CPU changes the first of them.
//
// Exit
//   0 for a cell that ran, kSkipped with a reason for a host that cannot run it, and kUsage
//   for arguments that name no work.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Args.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Futex.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/Mmap.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/Transfer.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_alloc_cells_process.h"
#include "bench_alloc_scaling_rows.h"
#include "bench_harness.h"

namespace alloc_memory {

namespace {

namespace eff = ::foundation::effects;
namespace os = ::foundation::os;

using alloc_cells::bytes_of_line;
using alloc_cells::Draws;
using alloc_cells::kCtx;
using alloc_cells::kGibibyte;
using alloc_cells::kKibibyte;
using alloc_cells::kMebibyte;
using alloc_cells::read_text;
using bench_alloc::BlockAlignment;
using bench_alloc::Stamp;
using ::fixy::ByteCount;

// The exit code of a cell that the host cannot run.
constexpr int kSkipped = 77;
// The exit code of arguments that name no work.
constexpr int kUsage = 2;

constexpr std::uint32_t kThreads = 8;
// The live bytes of all threads of a program that works on.
constexpr std::size_t kWorkingSet = 16 * kMebibyte;
// The replacements of a churn, for each block of a share.
constexpr std::size_t kReplacements = 10;
// The time of one slice of the work after a free.
constexpr std::uint64_t kSliceNanoseconds = 5000000;
constexpr std::uint64_t kNanosecondsOfSecond = 1000000000;

// The context of a thread that starts others, and that sets the helper.
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_starter() noexcept { return ::fixy::BgLoadCtx{eff::testing::bg()}; }

// ── Cells ──────────────────────────────────────────────────────────────

enum class Work : std::uint8_t {
    churn,
    works,
    sleeps,
};

enum class Sizes : std::uint8_t {
    small,
    medium,
    large,
};

enum class Allocator : std::uint8_t {
    ours_helper,
    ours,
    mimalloc,
    jemalloc,
    jemalloc_bg,
    snmalloc,
    glibc,
};

struct Cell final {
    Work work = Work::churn;
    Sizes sizes = Sizes::small;
    Allocator allocator = Allocator::ours;
};

// The sizes of a range.  Each of `doublings` powers of two from `least` on starts as many
// sizes as the others.  The small range has no doubling.
struct Range final {
    std::size_t least = 16;
    std::uint32_t doublings = 0;
    // The live bytes of a cell.  A large block needs more of them, or a thread has too few
    // blocks for a random order.
    std::size_t live = 512 * kMebibyte;
    // The replacements of one thread in one slice: 10,000 in a second, and 200 of the
    // large ones, because each replacement writes the whole block.
    std::uint32_t replacements_of_slice = 50;
};

[[nodiscard]] constexpr Range range_of(Sizes sizes) noexcept {
    switch (sizes) {
        case Sizes::small:
            return Range{};
        case Sizes::medium:
            return Range{.doublings = 10};
        case Sizes::large:
            return Range{.least = 64 * kKibibyte, .doublings = 7, .live = 2 * kGibibyte, .replacements_of_slice = 1};
        default:
            break;
    }
    ::fixy::unreachable();
}

// The multiples of 16 in the small range.
constexpr std::uint32_t kSmallSizes = 63;

// The mean size of a range.  The sizes of one doubling have 1.5 times its power as their
// mean.
[[nodiscard]] constexpr std::size_t mean_of(Range const& range) noexcept {
    if (range.doublings == 0) return 16 * (1 + kSmallSizes) / 2;
    std::size_t const sum = range.least * ((std::size_t{1} << range.doublings) - 1);
    return sum * 3 / 2 / range.doublings;
}

[[nodiscard]] std::size_t draw_size(Range const& range, Draws& draws) noexcept {
    if (range.doublings == 0) return std::size_t{16} * (1 + draws.next() % kSmallSizes);
    std::size_t const power = range.least << (draws.next() % range.doublings);
    return (power + draws.next() % power + 15) / 16 * 16;
}

// True for an allocator that this build holds.
[[nodiscard]] constexpr bool is_built(Allocator allocator) noexcept {
    switch (allocator) {
        case Allocator::ours_helper:
        case Allocator::ours:
        case Allocator::glibc:
            return true;
        case Allocator::mimalloc:
#if defined(CRUCIBLE_BENCH_MIMALLOC)
            return true;
#else
            return false;
#endif
        case Allocator::jemalloc:
        case Allocator::jemalloc_bg:
#if defined(CRUCIBLE_BENCH_JEMALLOC)
            return true;
#else
            return false;
#endif
        case Allocator::snmalloc:
#if defined(CRUCIBLE_BENCH_SNMALLOC)
            return true;
#else
            return false;
#endif
        default:
            break;
    }
    ::fixy::unreachable();
}

constexpr ::fixy::FixedArray<Work, 3> kWorks{Work::churn, Work::works, Work::sleeps};
constexpr ::fixy::FixedArray<Sizes, 3> kRanges{Sizes::small, Sizes::medium, Sizes::large};
constexpr ::fixy::FixedArray<Allocator, 7> kAllocators{
    Allocator::ours_helper, Allocator::ours,     Allocator::mimalloc, Allocator::jemalloc,
    Allocator::jemalloc_bg, Allocator::snmalloc, Allocator::glibc};

using CellTable = ::fixy::FixedList<Cell, kWorks.size() * kRanges.size() * kAllocators.size()>;

[[nodiscard]] consteval CellTable make_cells() {
    CellTable table{};
    for (Work const work : kWorks) {
        for (Sizes const sizes : kRanges) {
            for (Allocator const allocator : kAllocators) {
                if (!is_built(allocator)) continue;
                static_cast<void>(table.append(Cell{.work = work, .sizes = sizes, .allocator = allocator})
                                      .expect("the table has a place for each cell"));
            }
        }
    }
    return table;
}

constexpr CellTable kCells = make_cells();

using CellName = ::fixy::FixedText<96>;

// Adds the name of an enumerator, with a hyphen for each low line.
void add_word(CellName& name, ::fixy::TextView word) noexcept {
    for (char const character : word)
        name.append(character == '_' ? '-' : character).expect("the name of a cell fits its text");
}

// The family of a cell: its work and its sizes.
[[nodiscard]] CellName family_of(Cell const& cell) noexcept {
    CellName family{};
    add_word(family, ::fixy::enum_name_text(cell.work));
    add_word(family, "/");
    add_word(family, ::fixy::enum_name_text(cell.sizes));
    return family;
}

[[nodiscard]] CellName name_of(Cell const& cell) noexcept {
    CellName name = family_of(cell);
    ::fixy::FixedText<32> counts{};
    add_word(name, ::fixy::format(counts, "/{}MiB/{}t/", range_of(cell.sizes).live / kMebibyte, kThreads)
                       .expect("two counts fit their text"));
    add_word(name, ::fixy::enum_name_text(cell.allocator));
    return name;
}

// The cell of a name, or no value.  Complexity: linear in the cells.
[[nodiscard]] ::fixy::Option<Cell> cell_named(::fixy::TextView wanted) noexcept {
    for (Cell const& cell : kCells) {
        CellName const name = name_of(cell);
        if (name.view() == wanted) return ::fixy::some(cell);
    }
    return ::fixy::none;
}

// ── Readings ───────────────────────────────────────────────────────────

struct Memory final {
    std::uint64_t held = 0;
    std::uint64_t huge = 0;
    // The part of held that the program offered to the kernel (MADV_FREE).
    std::uint64_t offered = 0;
};

// The anonymous memory of the process.  Complexity: linear in the mapped pages.
[[nodiscard]] Memory read_memory() noexcept {
    ::fixy::FixedText<2048> const text = read_text<2048>("/proc/self/smaps_rollup");
    return Memory{.held = bytes_of_line(text.view(), "Anonymous:") + bytes_of_line(text.view(), "Private_Hugetlb:")
                        + bytes_of_line(text.view(), "Swap:"),
                  .huge = bytes_of_line(text.view(), "AnonHugePages:"),
                  .offered = bytes_of_line(text.view(), "LazyFree:")};
}

// The resident memory of the process as the kernel counts it, now and at its most.  Both
// hold the pages of its files too, so only their difference tells of the allocator.
struct Resident final {
    std::uint64_t now = 0;
    std::uint64_t most = 0;
};

[[nodiscard]] Resident read_resident() noexcept {
    ::fixy::FixedText<4096> const text = read_text<4096>("/proc/self/status");
    return Resident{.now = bytes_of_line(text.view(), "VmRSS:"), .most = bytes_of_line(text.view(), "VmHWM:")};
}

// The seconds after the last give at which a cell reads its memory.
constexpr std::uint32_t kLastSecond = 30;
constexpr ::fixy::FixedArray<std::uint32_t, 4> kReadSeconds{0, 1, 5, kLastSecond};

struct Readings final {
    std::uint64_t live = 0;
    std::uint64_t full = 0;
    std::uint64_t full_huge = 0;
    std::uint64_t full_offered = 0;
    std::uint64_t peak = 0;
    ::fixy::FixedArray<std::uint64_t, kReadSeconds.size()> held{};
    // At the last reading.
    std::uint64_t offered = 0;
};

// ── Stages ─────────────────────────────────────────────────────────────

// The stages that each worker passes.  The reader opens the next one after its reading.
enum class Stage : std::uint32_t {
    slots_stand,
    blocks_stand,
    blocks_gone,
    work_goes_on,
};

// The gate between the workers and the reader.  Each worker ends a stage and sleeps until
// the reader opens the next one.  The reader sleeps until each worker ended the stage.  So
// no worker touches memory while the reader reads, apart from the last stage.
class[[= ::foundation::transfer::synchronized{}]] StageGate final {
public:
    // Ends a stage for one worker, and waits until the reader opens the next one.
    void end_stage(Stage stage) noexcept {
        static_cast<void>(ends_.fetch_add_acq_rel(1));
        static_cast<void>(::fixy::futex::wake_all(kCtx, ends_).expect("a worker can wake the reader"));
        wait_until_(opened_, number_of_(stage) + 1);
    }

    // Waits until each worker ended the stage.
    void wait_for_ends(Stage stage) noexcept { wait_until_(ends_, (number_of_(stage) + 1) * kThreads); }

    // Opens the stage after this one.
    void open_after(Stage stage) noexcept {
        opened_.store_release(number_of_(stage) + 1);
        static_cast<void>(::fixy::futex::wake_all(kCtx, opened_).expect("the reader can wake the workers"));
    }

    [[nodiscard]] bool is_open_after(Stage stage) const noexcept { return opened_.load_acquire() > number_of_(stage); }

    // The live bytes of each worker, before it ends the stage blocks_stand.
    void add_live(std::uint64_t bytes) noexcept { static_cast<void>(live_.fetch_add_acq_rel(bytes)); }
    [[nodiscard]] std::uint64_t live() const noexcept { return live_.load_acquire(); }

private:
    [[nodiscard]] static constexpr std::uint32_t number_of_(Stage stage) noexcept {
        return static_cast<std::uint32_t>(stage);
    }

    static void wait_until_(::fixy::futex::FutexWord& word, std::uint32_t least) noexcept {
        for (std::uint32_t now = word.load_acquire(); now < least; now = word.load_acquire())
            static_cast<void>(::fixy::futex::wait(kCtx, word, now).expect("a thread can sleep until a stage ends"));
    }

    ::fixy::futex::FutexWord ends_{0};
    ::fixy::futex::FutexWord opened_{0};
    ::fixy::Atomic<std::uint64_t> live_{0};
};

// ── Workers ────────────────────────────────────────────────────────────

// The blocks of one worker in the slots from 0 to count(), and the draws of their sizes.
// Its slots are a block of the base in each cell, which stands from before the first
// reading to the end.
template <class A>
class Holder final {
public:
    Holder(Range const& range, ::fixy::thread::BesideIndex worker) noexcept
        : range_{range},
          stamp_{::fixy::narrow<std::uint8_t>(worker.raw() + 1).expect("a cell has few workers")},
          draws_{worker.raw()},
          slots_{::fixy::mint_heap_array_with<Slot>(
              kCtx.cap().alloc,
              ::fixy::HeapCount<Slot>::expect_fits(range.live / kThreads / mean_of(range), "the slots of a worker"),
              [](std::size_t) noexcept { return Slot{}; })} {}

    [[nodiscard]] std::size_t count() const noexcept { return count_; }
    [[nodiscard]] std::uint64_t live() const noexcept { return live_; }

    void fill_to(std::size_t count) noexcept {
        for (; count_ < count; ++count_)
            keep_(count_, take_());
    }
    void fill() noexcept { fill_to(slots_.size()); }

    // Gives a drawn block back, and takes one of a new size into its slot.
    void replace_one() noexcept {
        std::size_t const position = draws_.next() % count_;
        give_(release_(position));
        keep_(position, take_());
    }

    // Gives each block back.  Each next one is a drawn one of the rest.
    void empty() noexcept {
        while (count_ != 0) {
            std::size_t const position = draws_.next() % count_;
            Block drawn = release_(position);
            --count_;
            if (position != count_) keep_(position, release_(count_));
            give_(std::move(drawn));
        }
    }

private:
    using Block = bench_alloc::WrittenOf<A, BlockAlignment::natural>;
    using Slot = ::fixy::Option<Block>;

    [[nodiscard]] Block take_() noexcept {
        std::size_t const bytes = draw_size(range_, draws_);
        live_ += bytes;
        return A::template allocate_written<BlockAlignment::natural>(ByteCount{bytes}, stamp_);
    }
    void give_(Block block) noexcept {
        live_ -= A::bytes_of(std::as_const(block)).raw();
        A::template release_written<BlockAlignment::natural>(std::move(block), stamp_);
    }
    void keep_(std::size_t position, Block block) noexcept {
        if (slots_.exchange(position, Slot::some(std::move(block))).is_some())
            ::fixy::fatal("a worker keeps a block only in an empty slot");
    }
    [[nodiscard]] Block release_(std::size_t position) noexcept {
        return slots_.exchange(position, Slot{}).expect("a worker gives only a block that it holds");
    }

    Range const range_;
    Stamp const stamp_;
    Draws draws_;
    std::uint64_t live_ = 0;
    std::size_t count_ = 0;
    ::fixy::HeapArray<Slot> slots_;
};

// The work after a free: kWorkingSet of all threads, and a fixed count of replacements in
// each slice.  A slice that ends late makes the next one shorter.
template <class A>
void work_on(Holder<A>& holder, Range const& range, StageGate const& gate) noexcept {
    auto const sleeper = ::fixy::time::mint_bounded_sleep<kSliceNanoseconds>(kCtx);
    holder.fill_to(::fixy::max(kWorkingSet / kThreads / mean_of(range), std::size_t{1}));
    std::uint64_t slice_end = bench::detail::read_monotonic_ns();
    while (!gate.is_open_after(Stage::work_goes_on)) {
        for (std::uint32_t pair = 0; pair < range.replacements_of_slice; ++pair)
            holder.replace_one();
        slice_end += kSliceNanoseconds;
        std::uint64_t const now = bench::detail::read_monotonic_ns();
        if (now >= slice_end) continue;
        sleeper.sleep_for(::fixy::min(slice_end - now, kSliceNanoseconds)).expect("a worker sleeps to its next slice");
    }
}

// The whole work of one worker.
template <class A>
void run_worker(Cell const& cell, ::fixy::thread::BesideIndex worker, StageGate& gate) noexcept {
    Range const range = range_of(cell.sizes);
    Holder<A> holder{range, worker};
    gate.end_stage(Stage::slots_stand);
    holder.fill();
    if (cell.work == Work::churn) {
        for (std::size_t replaced = 0; replaced < kReplacements * holder.count(); ++replaced)
            holder.replace_one();
    }
    gate.add_live(holder.live());
    gate.end_stage(Stage::blocks_stand);
    holder.empty();
    gate.end_stage(Stage::blocks_gone);
    if (cell.work == Work::churn) return;
    if (cell.work == Work::works) work_on(holder, range, gate);
    gate.end_stage(Stage::work_goes_on);
    holder.empty();
}

// ── Reader ─────────────────────────────────────────────────────────────

// Reads the memory of the cell at each stage, while run_worker() runs on each worker.
[[nodiscard]] Readings read_cell(Cell const& cell, StageGate& gate) noexcept {
    auto const sleeper = ::fixy::time::mint_bounded_sleep<kLastSecond * kNanosecondsOfSecond>(kCtx);
    Readings readings{};
    gate.wait_for_ends(Stage::slots_stand);
    // The first reading touches the frames and the files that the next one needs.
    static_cast<void>(read_memory());
    Memory const base = read_memory();
    gate.open_after(Stage::slots_stand);
    gate.wait_for_ends(Stage::blocks_stand);
    // A thread of the allocator can give memory back at any time, so the two reads stand side by side.
    Resident const resident = read_resident();
    Memory const full = read_memory();
    readings.live = gate.live();
    readings.full = ::fixy::saturating_sub(full.held, base.held);
    readings.full_huge = ::fixy::saturating_sub(full.huge, base.huge);
    readings.full_offered = full.offered;
    if (readings.full < readings.live)
        ::fixy::fatal("the kernel gives {} bytes, and {} written bytes are live", readings.full, readings.live);
    gate.open_after(Stage::blocks_stand);
    gate.wait_for_ends(Stage::blocks_gone);
    std::uint64_t const start = bench::detail::read_monotonic_ns();
    readings.peak = readings.full + ::fixy::saturating_sub(read_resident().most, resident.now);
    if (cell.work != Work::churn) {
        for (std::size_t place = 0; place < kReadSeconds.size(); ++place) {
            auto const index = ::fixy::Index<kReadSeconds.size()>::check(place).expect("the loop stays in the table");
            std::uint64_t const due = start + kReadSeconds.at(index) * kNanosecondsOfSecond;
            std::uint64_t const now = bench::detail::read_monotonic_ns();
            if (now < due) sleeper.sleep_for(due - now).expect("the reader sleeps to its next reading");
            Memory const memory = read_memory();
            readings.held.set(index, ::fixy::saturating_sub(memory.held, base.held));
            readings.offered = memory.offered;
            if (place == 0) gate.open_after(Stage::blocks_gone);
        }
        gate.open_after(Stage::work_goes_on);
    } else {
        gate.open_after(Stage::blocks_gone);
    }
    return readings;
}

template <class A>
[[nodiscard]] Readings run_with(Cell const& cell) noexcept {
    StageGate gate{};
    Readings readings{};
    auto const work = [cell, &gate](::fixy::thread::BesideIndex worker) noexcept { run_worker<A>(cell, worker, gate); };
    auto const read = [cell, &gate, &readings]() noexcept { readings = read_cell(cell, gate); };
    ::fixy::thread::run_beside_each(grant_starter(), ::fixy::thread::ThreadOptions{},
                                    ::fixy::thread::BesideCount<kThreads>::check(kThreads).expect(
                                        "a cell has exactly the most threads of its door"),
                                    work, read)
        .expect("the bench starts its threads");
    return readings;
}

[[nodiscard]] Readings run_allocator(Cell const& cell) noexcept {
    switch (cell.allocator) {
        case Allocator::ours_helper:
            ::fixy::pages::set_memory_helper(grant_starter(), ::fixy::pages::MemoryHelper::on);
            return run_with<bench_alloc::BaseAdapter>(cell);
        case Allocator::ours:
            ::fixy::pages::set_memory_helper(grant_starter(), ::fixy::pages::MemoryHelper::off);
            return run_with<bench_alloc::BaseAdapter>(cell);
#if defined(CRUCIBLE_BENCH_MIMALLOC)
        case Allocator::mimalloc:
            return run_with<bench_alloc::MimallocAdapter>(cell);
#else
        case Allocator::mimalloc:
            break;
#endif
#if defined(CRUCIBLE_BENCH_JEMALLOC)
        // The start of the process sets the background threads (environment_of()).
        case Allocator::jemalloc:
        case Allocator::jemalloc_bg:
            return run_with<bench_alloc::JemallocAdapter>(cell);
#else
        case Allocator::jemalloc:
        case Allocator::jemalloc_bg:
            break;
#endif
#if defined(CRUCIBLE_BENCH_SNMALLOC)
        case Allocator::snmalloc:
            return run_with<bench_alloc::SnmallocAdapter>(cell);
#else
        case Allocator::snmalloc:
            break;
#endif
        case Allocator::glibc:
            return run_with<bench_alloc::GlibcAdapter>(cell);
        default:
            break;
    }
    ::fixy::fatal("the table holds only the cells of the allocators of this build");
}

// Does the work of a cell, and prints the fields of its group `memory`.
[[nodiscard]] int print_work(Cell const& cell) noexcept {
    Readings const readings = run_allocator(cell);
    bench::print("\"live\": {}, \"full\": {}, \"full_huge\": {}, \"full_offered\": {}, \"peak\": {}", readings.live,
                 readings.full, readings.full_huge, readings.full_offered, readings.peak);
    if (cell.work != Work::churn) {
        for (std::size_t place = 0; place < kReadSeconds.size(); ++place) {
            auto const index = ::fixy::Index<kReadSeconds.size()>::check(place).expect("the loop stays in the table");
            bench::print(", \"held_{}s\": {}", kReadSeconds.at(index), readings.held.at(index));
        }
        bench::print(", \"offered_{}s\": {}", kLastSecond, readings.offered);
    }
    return 0;
}

// ── Fresh frames ───────────────────────────────────────────────────────

struct FrameRegion final {
    using permission_row = eff::Row<>;
};

// The memory that the fresh frames of a cell take: more than an allocator held in any run
// of the cell.
[[nodiscard]] constexpr std::size_t frames_of(Cell const& cell) noexcept { return range_of(cell.sizes).live / 4 * 7; }

constexpr std::size_t kPageBytes = 4 * kKibibyte;

// Takes memory in huge pages, writes each page, and prints the bytes that came in huge
// pages.  The end of the process gives the frames back to the kernel in whole blocks.
[[nodiscard]] int print_frames(std::uint64_t mebibytes) noexcept {
    auto owner = ::foundation::permissions::mint_permission_root<FrameRegion>();
    auto region = ::fixy::mmap::mint_mmap_anon<::fixy::atom::mmap::with_prot<::fixy::mmap::prot::WriteCopy>,
                                               ::fixy::atom::mmap::with_share<::fixy::mmap::share::Anonymous>>(
                      kCtx, owner, ByteCount{mebibytes * kMebibyte})
                      .expect("the host maps the fresh frames")
                      .consume();
    ::foundation::linear::drop(std::move(owner));
    // A kernel with no huge pages refuses the advice, and the share is then zero.
    static_cast<void>(::fixy::mmap::advise<::fixy::mmap::advice::HugePage>(kCtx, region));
    ::fixy::View<std::byte> const bytes = region.template view<std::byte>().expect("a mapping holds bytes");
    for (std::size_t first = 0; first < bytes.size(); first += kPageBytes)
        *bytes.get(first).expect("the page is in the mapping") = std::byte{1};
    bench::clobber_memory();
    bench::print("{}\n", read_memory().huge);
    return 0;
}

// ── Processes of a cell ────────────────────────────────────────────────

constexpr ::fixy::TextView kFramesArgument{"--frames"};
constexpr ::fixy::TextView kWorkArgument{"--work"};
// The longest wait for a process of a cell.
constexpr ::fixy::process::WaitLimit kLongestWait{180000};

// The environment of the process that does the work.  Only jemalloc-bg has an entry, which
// is the way in which the user of jemalloc turns its background threads on.
[[nodiscard]] ::fixy::process::ProgramEnvironment environment_of(Cell const& cell) noexcept {
    ::fixy::process::ProgramEnvironment environment{};
    if (cell.allocator == Allocator::jemalloc_bg) {
        environment.set(::fixy::process::EnvironmentName{"JE_MALLOC_CONF"}, "background_thread:true")
            .expect("one entry fits the environment");
    }
    return environment;
}

// Runs this program again with an option and its value, and gives its report.
[[nodiscard]] ::fixy::process::ChildReport run_self(::fixy::TextView option, ::fixy::TextView value,
                                                    ::fixy::process::ProgramEnvironment const& environment) noexcept {
    ::fixy::process::ProgramArguments arguments{};
    arguments.append(option).expect("the two arguments fit their list");
    arguments.append(value).expect("the two arguments fit their list");
    os::RootSet const roots =
        ::fixy::fs::mint_root_set(::fixy::InitLoadCtx{eff::testing::init()}, ::fixy::fs::RootPlan{});
    ::fixy::process::ProgramPath const self =
        ::fixy::sanitize_absolute_path(
            ::fixy::mint_tagged<::fixy::tags::source::External>(::fixy::TextView{"/proc/self/exe"}))
            .expect("the path of the program is a sanitized path");
    ::fixy::process::ProgramChild child =
        ::fixy::process::start_program(kCtx, roots.ref(), self, arguments, environment)
            .expect("the bench starts itself");
    return ::fixy::process::wait_program_within(std::move(child), kLongestWait)
        .expect("the bench waits for its own process");
}

// Runs a cell: its fresh frames, its work, and its line of JSON.
[[nodiscard]] int run_cell(Cell const& cell) noexcept {
    ::fixy::FixedText<8192> const host = read_text<8192>("/proc/meminfo");
    if (bytes_of_line(host.view(), "MemAvailable:") < 2 * frames_of(cell)) {
        ::fixy::report(::fixy::Sink::Err, "the cell does not run: the host has too little free memory\n");
        return kSkipped;
    }
    if (!alloc_cells::stay_on_one_node()) {
        ::fixy::report(::fixy::Sink::Err, "the cell does not run: the host does not name the CPUs of its node\n");
        return kSkipped;
    }
    ::fixy::FixedText<32> mebibytes{};
    ::fixy::process::ChildReport const frames = run_self(
        kFramesArgument, ::fixy::format(mebibytes, "{}", frames_of(cell) / kMebibyte).expect("a count fits its text"),
        ::fixy::process::ProgramEnvironment{});
    if (!frames.is_exit_with(0)) {
        ::fixy::report(::fixy::Sink::Err, "the process of the fresh frames failed:\n{}", frames.output());
        return 1;
    }
    std::uint64_t const huge =
        bench::detail::leading_number(frames.output()).expect("the process prints the bytes of its huge pages");
    CellName const name = name_of(cell);
    CellName const family = family_of(cell);
    ::fixy::process::ChildReport const work = run_self(kWorkArgument, name.view(), environment_of(cell));
    if (!work.is_exit_with(0)) {
        ::fixy::report(::fixy::Sink::Err, "the process of the work failed:\n{}", work.output());
        return 1;
    }
    bench::print("{{\"cell\": \"{}\", \"family\": \"{}\", \"host\": \"plain\", \"memory\": {{{}}}, ", name.view(),
                 family.view(), work.output());
    bench::print("\"frames\": {{\"asked\": {}, \"huge\": {}}}}}\n", frames_of(cell), huge);
    return 0;
}

// ── Arguments ──────────────────────────────────────────────────────────

// The expected seconds of a cell, from a run of each one: the last reading, the writes of
// the fresh frames and the writes of the blocks.
[[nodiscard]] constexpr std::uint32_t seconds_of(Cell const& cell) noexcept {
    return cell.work == Work::churn ? 2 : kLastSecond + 1;
}

[[nodiscard]] int print_list() noexcept {
    for (Cell const& cell : kCells) {
        CellName const name = name_of(cell);
        CellName const family = family_of(cell);
        bench::print("{{\"cell\": \"{}\", \"family\": \"{}\", \"host\": \"plain\", ", name.view(), family.view());
        bench::print("\"seconds\": {}, \"bytes\": {}, \"threads\": {}}}\n", seconds_of(cell), frames_of(cell),
                     kThreads);
    }
    return 0;
}

[[nodiscard]] int refuse_arguments(::fixy::TextView reason) noexcept {
    ::fixy::report(::fixy::Sink::Err,
                   "{}\nusage: bench_alloc_memory --list, or bench_alloc_memory --cell NAME --counts\n", reason);
    return kUsage;
}

[[nodiscard]] int run_bench(::fixy::os::Args const& arguments) noexcept {
    auto const argument = [&arguments](std::size_t position) noexcept {
        if (position >= arguments.size()) return ::fixy::TextView{};
        return arguments.get(position).expect("the position is below the count of the arguments").view();
    };
    if (arguments.size() == 1 || argument(1) == "--list") return print_list();
    if (argument(1) == kFramesArgument) {
        return bench::detail::leading_number(argument(2))
            .match([](std::uint64_t mebibytes) noexcept { return print_frames(mebibytes); },
                   []() noexcept { return refuse_arguments("--frames takes a count of MiB"); });
    }
    bool const is_work = argument(1) == kWorkArgument;
    bool const is_cell = argument(1) == "--cell" && argument(3) == "--counts";
    if (!is_work && !is_cell) return refuse_arguments("the arguments name no work");
    return cell_named(argument(2))
        .match([is_work](Cell cell) noexcept { return is_work ? print_work(cell) : run_cell(cell); },
               []() noexcept { return refuse_arguments("the table has no cell of this name"); });
}

}  // namespace

}  // namespace alloc_memory

int main() { return alloc_memory::run_bench(::fixy::os::args()); }
