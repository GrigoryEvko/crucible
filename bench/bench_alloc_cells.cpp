// The cells of the allocator: the memory and the work of one piece of work
// (bench_alloc_cells_table.h).
//
//   bench_alloc_cells [--list]
//                    one line of JSON for each cell: its name, its family, the
//                    condition of its host, its expected seconds, the most
//                    memory that it takes and the count of the threads that run
//                    at the same time in all its processes
//   bench_alloc_cells --cell NAME --counts
//                    runs one cell and prints one line of JSON.  This process
//                    measures the memory, and it starts itself for the two other
//                    parts.  It needs no quiet core.  The memory, the mappings and the
//                    system calls repeat exactly when setarch -R starts the
//                    program.  The faults can move by some counts, also with the
//                    way in which the kernel holds the file of the program in
//                    memory
//   bench_alloc_cells --instructions NAME
//                    prints the instructions of a take, of a give and of a round
//                    of one cell, the last one in hundredths.  The program starts
//                    itself with it, because the reads of the counter take most
//                    of the time of a cell
//   bench_alloc_cells --calls NAME
//                    prints the system calls of one cell.  The program starts
//                    itself with it, because a tracer counts them
//
// Values
//   A smaller value is better in each field.  Each value but live_peak is the
//   growth of the process from its base.  The base is a reading that the
//   program takes after the root of the allocator started, and after the
//   program made its own table and touched it.  Only the cell of start_root has
//   its base before the root, and it has no table.  A value that went down since
//   the base is 0.
//     peak             the largest resident memory of a reading.  For a program of real
//                      size, the pages that its blocks use (bench_alloc_cells_programs.cpp)
//     mapped_peak      the largest address space of a reading
//     live_peak        the largest sum of the bytes of the live blocks, which is
//                      the total in the name of the cell
//     held_0s          the resident memory after the last give, and after the rest
//                      of a cell with one
//     held_1s, held_5s, held_10s
//                      the resident memory after so many seconds of small work
//                      (bench_alloc_cells_turns.cpp)
//     faults           the page faults that read no disk.  A first run of a page
//                      of the code can add some
//     mappings         the largest count of the mappings of a reading
//     system_calls     the system calls of the work
//     take_instructions, give_instructions
//                      the median of the instructions of one call
//     round_instructions
//                      the instructions of the takes and of the gives, divided by
//                      the takes, in hundredths.  A slow path that runs more often
//                      shows here and not in the medians
//   A field that the host cannot measure is absent.
//   The kernel gives random addresses to the maps of a process.  One page of a
//   table of the allocator covers 2 GiB of addresses, so the memory and the
//   faults of a cell can differ by one page from run to run.  When setarch -R
//   starts the program, the addresses and thus the memory are equal in each run.
//   The table of the program is four blocks of 1 MiB in each other cell, so each
//   one starts from the same state of the allocator.  The four blocks touch one
//   page of its records, so some cells of large slots have one page less than
//   without the table.
//   The move onto one node comes before each base.  It touches two pages that
//   the start of the root also needs: the page of the fork epoch and the page of
//   the identity counters.  So the memory of start_root is two pages less than
//   the memory of a first start.
//
// Readings
//   The program reads the process at fixed places of the work: while the blocks
//   of a round stand and each of their bytes is written, and after the last
//   give.  A cell of many rounds reads about kReadings of them.  So a peak that
//   exists only inside one call of the allocator is in no value, and a peak of a
//   round without a reading is in no value either.
//   The kernel keeps the largest resident memory itself (VmHWM), but an unmap
//   adds it up from counters that each CPU holds back.  It can then miss some
//   MiB for each CPU of the thread.  The largest address space of the kernel
//   (VmPeak) holds the start of the root, which maps 1 TiB more for a moment
//   than it keeps.  So no value comes from these two.
//   Each reading walks the page tables, and it is exact.
//
// Instructions
//   The program reads the counter of the instructions of its thread in user space
//   before and after each take and each give.  It takes out the count of an empty
//   pair of reads.  Each call counts, because a refill of a bin comes after a
//   number of takes that follows the size of the block.  A program that counts
//   only some calls can meet the refills too often or never.
//   Each read of the counter enters the kernel, and in a virtual machine it also
//   leaves the machine.  So a process of its own counts the instructions, with
//   fewer blocks than the cell has (counted_part).  It has the same pattern and
//   the same sizes.  The process that measures the memory makes no such read.
//   The count of each call stays, so a median is exact to one instruction for a
//   block of each size.  A long take moves by some instructions from run to run.
//   A count holds some instructions of this program around the call, so compare it
//   only with a count of the same program.
//   A cell whose median stands on the border of two paths has only its round
//   (Medians of the table).  start_root and arena have no counts
//   (has_instructions).
//   A processor has few counters, and the kernel gives them to all events of the
//   host in turns.  The process that counts gives no number when its event had to
//   wait for one time.  The host of a virtual machine can also take the events of
//   some time away with no sign.  Then a call counts less than an empty pair, or a
//   loop of a known length has a wrong count, and the process gives no number too.
//   A build with a sanitizer has no counts.  In each of these cases, the process
//   ends with a text that names the cell and the reason (NoCount).  The three
//   fields are then absent, and the program writes that text to the standard error.
//   These facts of the host and of the build change a count:
//     - The compiler and its -march
//     - The version of the kernel, for a new span: the take reads its node through
//       the vDSO, which is code of the kernel in user space
//     - The size of the last cache, for the clear of a block that is larger than
//       the start of the stores past the caches
//
// System calls
//   The program starts itself again, and that process traces two children.  One
//   does the work of the cell, and the other only makes the table.  The difference
//   is the count.  No child reads the process or the counter.
//
// Memory
//   The resident memory is the anonymous pages, the private pages of hugetlbfs
//   and the pages that the host moved to its swap.  A page of a file holds code
//   of the program, so it is in no value.  The page tables of the kernel are in
//   no value.
//   While blocks stand, the program compares each reading with their written
//   bytes.  Less resident memory than that is not possible, so the program then
//   ends with an error.  The reading is of the whole process, so the check
//   misses a gap up to the memory of the base.
//
// Host
//   The mode of the large pages and a limit of the address space change the
//   values of a cell.  So a cell runs only on a host that gives large pages on
//   request alone, and in a process with no limit of its address space.  Each
//   reason to skip a cell is a state that does not change by itself.  So the
//   program compares a cell with all the memory of the host, and the caller
//   waits until enough of that memory is free.
//
// Node
//   The allocator keeps its free memory by node, so a thread that moves to
//   another node takes new memory there, and the cell has a second result.  So
//   the program stays on the CPUs of the node where it starts, and it prefers
//   the memory of that node.  A thread with a memory policy also takes no page
//   fault of the balancing of the nodes, which the kernel adds to a run of more
//   than a second.
//
// Exit
//   0 for a cell that ran, kSkipped with a reason for a host that cannot run
//   the cell, and kUsage for arguments that name no work.

#include <crucible/warden/CpuTopology.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Args.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/CpuList.h>
#include <fixy/os/Fs.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/Pages.h>
#include <fixy/os/PerfEvent.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <foundation/AlignedBytes.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_alloc_cells_process.h"
#include "bench_alloc_cells_table.h"
#include "bench_harness.h"

namespace alloc_cells {

namespace {

// The exit code of a cell that the host cannot run.
constexpr int kSkipped = 77;
// The exit code of arguments that name no work.
constexpr int kUsage = 2;

// ── Node of a cell ─────────────────────────────────────────────────────

// The CPUs of a node that the process can run on, or the empty set when the host
// names none.
[[nodiscard]] ::fixy::AffinityMask read_cpus_of(::fixy::NumaNodeId node) noexcept {
    os::AbsolutePathText<64> path{"/sys/devices/system/node/node"};
    path.append_decimal(std::uint64_t{node.raw()}).expect("the number of a node fits its path");
    path.append(::fixy::TextView{"/cpulist"}).expect("the path of a node fits its text");
    ::fixy::FixedText<4096> text{};
    if (os::read_file(kCtx.cap().io, kCtx.cap().block, path.c_text(), text).is_err()) return ::fixy::AffinityMask{};
    std::size_t const end = ::fixy::find(text.view(), '\n').value_or(text.size());
    ::fixy::AffinityMask const cpus = bench::cpus_of_bench_host(
        ::fixy::topology::parse_cpu_list(crucible::warden::detail::text_prefix(text.view(), end)));
    ::fixy::AffinityMask const allowed =
        bench::cpus_of_bench_host(crucible::warden::allowed_cpus(::fixy::InitLoadCtx{eff::testing::init()}));
    return ::fixy::AffinityLattice::meet(allowed, cpus);
}

// Keeps the process on the node of the calling CPU (the node).  Gives false when
// the host does not name that node or its CPUs.
[[nodiscard]] bool stay_on_one_node() noexcept {
    ::fixy::Option<::fixy::NumaNodeId> found = os::current_node().ok();
    if (found.is_none()) return false;
    ::fixy::NumaNodeId const node = std::move(found).expect("the test above found a node");
    ::fixy::AffinityMask const cpus = read_cpus_of(node);
    if (cpus.popcount() == 0) return false;
    ::fixy::sched::apply_affinity_to_mask(::fixy::InitLoadCtx{eff::testing::init()}, bench::detail::affinity_read_key,
                                          bench::detail::affinity_set_key, cpus)
        .expect("a thread can run on fewer of the CPUs of its process")
        .keep();
    ::fixy::numa::set_thread_memory_policy(
        kCtx, ::fixy::numa::ThreadMemoryPolicy{.kind = ::fixy::numa::ThreadPolicyKind::preferred,
                                               .nodes = ::fixy::numa_node_set_of(node)})
        .expect("a thread can prefer the node of its CPUs");
    return true;
}

// ── Instructions ───────────────────────────────────────────────────────

// The most blocks that stand while a process counts instructions
// (counted_part), and the most takes and the most gives of such a process.  So
// blocks of 1 KiB stand with 64 MiB.  With less memory the heap keeps fewer empty
// chunks, and the round of such a block moves by more than its noise.
constexpr std::size_t kMostCounted = 65536;
constexpr std::size_t kMostCalls = 4 * kMostCounted;

// True for a pattern that rests at its end.
[[nodiscard]] constexpr bool has_rest(Pattern pattern) noexcept {
    return pattern == Pattern::phase_rest || pattern == Pattern::mix_rest;
}

// True for a pattern that takes and gives its own blocks many times.  An arena
// takes the blocks itself, and start_root takes one.  The calls of a pattern with a
// rest are those of the same pattern without one.
[[nodiscard]] constexpr bool has_instructions(Pattern pattern) noexcept {
    return pattern != Pattern::start_root && pattern != Pattern::arena && !has_rest(pattern)
        && !replays_program(pattern);
}

// The instructions of each call of one kind.  The count of each call stays, so
// the median is the exact count of one call.
class CallCounts final {
public:
    // Drops each count, and writes each slot, so a later write touches no page for
    // the first time.
    void clear() noexcept {
        count_ = 0;
        sum_ = 0;
        values_.fill(1);
        bench::clobber_memory();
    }

    void add(std::uint32_t value) noexcept {
        values_.set(::fixy::Index<kMostCalls>::check(count_).expect("a cell makes at most kMostCalls calls"), value);
        ++count_;
        sum_ += value;
    }

    [[nodiscard]] std::uint64_t count() const noexcept { return count_; }
    [[nodiscard]] std::uint64_t sum() const noexcept { return sum_; }

    // The smallest value that more than half of the calls do not pass.
    // Complexity: 32 passes over the calls.
    [[nodiscard]] std::uint64_t median() const noexcept {
        ::fixy::View<std::uint32_t const> const calls =
            values_.view().window(0, count_).expect("the slots hold each call");
        std::uint64_t least = 0;
        std::uint64_t most = UINT32_MAX;
        while (least < most) {
            std::uint64_t const middle = least + (most - least) / 2;
            std::size_t within = 0;
            for (std::uint32_t const value : calls)
                within += value <= middle ? 1U : 0U;
            if (within > count_ / 2) {
                most = middle;
            } else {
                least = middle + 1;
            }
        }
        return least;
    }

private:
    ::fixy::FixedArray<std::uint32_t, kMostCalls> values_{};
    std::size_t count_ = 0;
    std::uint64_t sum_ = 0;
};

// The counts of the takes and of the gives.  They are in static memory, because a
// frame does not hold them, and the heap is what the cell measures.  The owner is
// the thread of the cell.
constinit CallCounts take_counts{};
constinit CallCounts give_counts{};

// The instructions of a cell (the instructions).
struct Instructions final {
    std::uint64_t take = 0;
    std::uint64_t give = 0;
    // In hundredths.
    std::uint64_t round = 0;
};

// Why a process has no instructions of its cell (the instructions).
enum class NoCount : std::uint8_t {
    // The build has a sanitizer, or the host gives no such counter to the program.
    no_counter,
    // The event had to wait for a counter of the processor.
    waited,
    // The two times of a count came from two moments in each read of the door.
    torn,
    // The kernel gave an error to a read.
    refused_read,
    // A call counts less than an empty pair of reads, or more than 32 bits hold.
    wrong_call,
    // A loop of a known length has a wrong count.
    wrong_loop,
    // The cell made no take.
    no_take,
};

[[nodiscard]] constexpr ::fixy::TextView text_of(NoCount reason) noexcept {
    switch (reason) {
        case NoCount::no_counter:
            return "the host has no counter of them for this program, or the build has a sanitizer";
        case NoCount::waited:
            return "the event had to wait for a counter of the processor, because other events of the host took them all";
        case NoCount::torn:
            return "a switch of the thread came into each read of one count";
        case NoCount::refused_read:
            return "the kernel gave an error to a read of the counter";
        case NoCount::wrong_call:
            return "a call counts less than an empty pair of reads, so the host took the counter away";
        case NoCount::wrong_loop:
            return "a loop of a known length has a wrong count, so the host took the counter away";
        case NoCount::no_take:
            return "the cell made no take";
        default:
            break;
    }
    ::fixy::unreachable();
}

// The most instructions that a thousand turns of a loop count too many or too few.  An
// interrupt in a loop adds one or two, and some pairs of reads count one less.
constexpr std::uint64_t kLoopNoise = 3;

// True when a loop of a thousand more turns has a thousand times a whole number of
// instructions more.  Each turn has the same instructions, so no other growth is a
// right count.
[[nodiscard]] constexpr bool is_thousand_turns(std::uint64_t less, std::uint64_t more) noexcept {
    if (more < less + 1000 - kLoopNoise) return false;
    std::uint64_t const grown = more - less;
    std::uint64_t const nearest = (grown + 500) / 1000 * 1000;
    return ::fixy::max(grown, nearest) - ::fixy::min(grown, nearest) <= kLoopNoise;
}

// Three loops pass when the middle one counts two instructions more.  A loop that lost
// four instructions does not pass.
static_assert(is_thousand_turns(3132, 6134) && is_thousand_turns(6134, 9131));
static_assert(!is_thousand_turns(3132, 6128) && !is_thousand_turns(3132, 3132) && !is_thousand_turns(2, 1));

// The counter of the instructions of the calling thread in user space.  A counter
// that no event opened counts nothing.  The first read with no count decides: the
// counter keeps the reason, and finish() gives it in place of the counts.
class InstructionCounter final {
public:
    InstructionCounter() noexcept = default;
    explicit InstructionCounter(::fixy::perf::PerfEventHandle handle) noexcept : handle_{std::move(handle)} {}

    // Measures the count of a pair of reads with nothing between them: the median
    // of many pairs, because some pairs count one instruction less.  The pairs use
    // take_counts, which the caller clears after it.
    void start() noexcept {
        if (!handle_.is_open()) return;
        for (int turn = 0; turn < 1000; ++turn) {
            read_before_();
            read_after_();
            add_(take_counts);
        }
        empty_ = take_counts.median();
        expect_known_loops_();
    }

    // Runs one call, and adds its instructions to counts.  The two reads keep their counts
    // in the counter, because a count that is live during the call would add its own
    // moves to the instructions.
    template <class Body>
    [[nodiscard, gnu::always_inline]] auto count(CallCounts& counts, Body const& body) noexcept {
        if (!handle_.is_open()) return body();
        read_before_();
        auto result = body();
        read_after_();
        add_(counts);
        return result;
    }

    // The instructions of the cell, or the reason of a count that is missing.
    [[nodiscard]] ::fixy::Result<Instructions, NoCount> finish() noexcept {
        if (!handle_.is_open()) return ::fixy::err(NoCount::no_counter);
        expect_known_loops_();
        if (take_counts.count() == 0) lose_(NoCount::no_take);
        for (NoCount const reason : loss_)
            return ::fixy::err(reason);
        std::uint64_t const sum = take_counts.sum() + give_counts.sum();
        return Instructions{.take = take_counts.median(),
                            .give = give_counts.median(),
                            .round = (100 * sum + take_counts.count() / 2) / take_counts.count()};
    }

private:
    // Keeps the first reason.
    CRUCIBLE_COLD void lose_(NoCount reason) noexcept {
        if (loss_.is_none()) loss_ = ::fixy::some(reason);
    }

    // The two reads around a call.  They are not inline, so a pair of them adds the same
    // count around each call.
    [[gnu::noinline]] void read_before_() noexcept { before_ = read_(); }
    [[gnu::noinline]] void read_after_() noexcept { after_ = read_(); }

    // The count of this moment.  A read with no count keeps its reason.
    [[nodiscard]] ::fixy::Option<std::uint64_t> read_() noexcept {
        return ::fixy::perf::read_timed_count(kCtx, handle_.ref())
            .match(
                [this](::fixy::perf::TimedCount read) noexcept {
                    ::fixy::Option<std::uint64_t> const count = read.whole();
                    if (count.is_none()) [[unlikely]]
                        lose_(NoCount::waited);
                    return count;
                },
                [this](os::Errno error) noexcept {
                    lose_(error == os::Errno::eagain ? NoCount::torn : NoCount::refused_read);
                    return ::fixy::Option<std::uint64_t>{};
                });
    }

    // Adds the instructions between the two reads when both have a count.
    [[gnu::noinline]] void add_(CallCounts& counts) noexcept {
        for (std::uint64_t const first : before_) {
            for (std::uint64_t const last : after_) {
                if (last < first + empty_) return lose_(NoCount::wrong_call);
                return ::fixy::narrow<std::uint32_t>(last - first - empty_)
                    .match([&counts](std::uint32_t value) noexcept { counts.add(value); },
                           [this]() noexcept { lose_(NoCount::wrong_call); });
            }
        }
    }

    // Three loops of a known length must grow by whole turns.
    void expect_known_loops_() noexcept {
        for (std::uint64_t const one : count_loop_(1000)) {
            for (std::uint64_t const two : count_loop_(2000)) {
                for (std::uint64_t const three : count_loop_(3000)) {
                    if (!is_thousand_turns(one, two) || !is_thousand_turns(two, three)) lose_(NoCount::wrong_loop);
                }
            }
        }
    }

    [[nodiscard, gnu::noinline]] ::fixy::Option<std::uint64_t> count_loop_(std::uint64_t turns) noexcept {
        read_before_();
        for (std::uint64_t turn = 0; turn < turns; ++turn)
            bench::do_not_optimize(turn);
        read_after_();
        for (std::uint64_t const first : before_) {
            for (std::uint64_t const last : after_)
                return ::fixy::some(last - first);
        }
        return ::fixy::none;
    }

    ::fixy::perf::PerfEventHandle handle_{};
    ::fixy::Option<std::uint64_t> before_{};
    ::fixy::Option<std::uint64_t> after_{};
    std::uint64_t empty_ = 0;
    ::fixy::Option<NoCount> loss_{};
};

// True in a build with AddressSanitizer or ThreadSanitizer.  The code that a
// sanitizer puts around a call moves the count from run to run.
constexpr bool kIsSanitized =
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
    true;
#else
    false;
#endif

// The counter of the calling thread.  A host that gives no such counter, and a
// build with a sanitizer, give one that is not open.
[[nodiscard]] InstructionCounter open_instruction_counter() noexcept {
    if (kIsSanitized) return InstructionCounter{};
    return ::fixy::perf::mint_perf_event(kCtx, ::fixy::perf::hardware_event(::fixy::perf::HardwareEvent::instructions),
                                         ::fixy::perf::SamplePeriod{0}, ::fixy::process::current_thread(kCtx))
        .match(
            [](::fixy::Linear<::fixy::perf::PerfEventHandle> opened) noexcept {
                return InstructionCounter{std::move(opened).consume()};
            },
            [](os::Errno) noexcept { return InstructionCounter{}; });
}

// ── Meter ──────────────────────────────────────────────────────────────

// The values of a cell (the values).
struct Counts final {
    std::uint64_t peak = 0;
    std::uint64_t mapped_peak = 0;
    std::uint64_t live_peak = 0;
    std::uint64_t held = 0;
    std::uint64_t faults = 0;
    std::uint64_t mappings = 0;
    ::fixy::Result<Instructions, NoCount> instructions{::fixy::err(NoCount::no_counter)};
};

// What a process measures.
enum class Pass : std::uint8_t {
    // The memory, the faults and the mappings.
    memory,
    // The instructions of the takes and of the gives.
    instructions,
    // The system calls.  The tracer counts them, so the meter makes none.
    calls,
};

// The takes, the writes and the gives of a cell, the sum of the live bytes, and
// the largest readings.  The owner is the thread of the cell.
class Meter final {
public:
    Meter(Cell const& cell, Pass pass) noexcept
        : pass_{pass},
          counter_{pass == Pass::instructions && has_instructions(cell.pattern) ? open_instruction_counter()
                                                                                : InstructionCounter{}} {}

    // Starts the counter, or takes the base.  The program reads two times, so the
    // second reading touches no page for the first time.
    void start() noexcept {
        if (pass_ == Pass::instructions) {
            counter_.start();
            take_counts.clear();
            give_counts.clear();
        }
        if (pass_ != Pass::memory) return;
        static_cast<void>(read_process());
        base_ = read_process();
        most_ = base_;
    }

    template <std::size_t Align>
    [[nodiscard]] ::foundation::UnwrittenBytes<Align> take(::fixy::BlockBytes<Align> bytes) noexcept {
        add_live_(bytes.raw());
        return counter_.count(take_counts,
                              [bytes]() noexcept { return ::foundation::mint_aligned_bytes(kCtx.cap().alloc, bytes); });
    }

    template <std::size_t Align>
    [[nodiscard]] ::foundation::AlignedBytes<Align> take_zeroed(::fixy::BlockBytes<Align> bytes) noexcept {
        add_live_(bytes.raw());
        return counter_.count(take_counts, [bytes]() noexcept {
            return ::foundation::mint_aligned_bytes_zeroed(kCtx.cap().alloc, bytes);
        });
    }

    // The first write of each byte of a block.  The barrier keeps the write also
    // where nothing reads the block.
    template <std::size_t Align>
    [[nodiscard]] ::foundation::AlignedBytes<Align> write(::foundation::UnwrittenBytes<Align> block) noexcept {
        ::foundation::AlignedBytes<Align> written = std::move(block).fill(std::uint8_t{1});
        bench::clobber_memory();
        return written;
    }

    // The write of each byte of a block whose bytes read zero.
    template <std::size_t Align>
    [[nodiscard]] ::foundation::AlignedBytes<Align> write(::foundation::AlignedBytes<Align> block) noexcept {
        ::fixy::fill(block.view(), std::uint8_t{2});
        bench::clobber_memory();
        return block;
    }

    template <std::size_t Align>
    void give(::foundation::AlignedBytes<Align> block) noexcept {
        live_ -= block.size();
        static_cast<void>(counter_.count(give_counts, [&block]() noexcept {
            ::foundation::AlignedBytes<Align> const ended{std::move(block)};
            return ::fixy::Unit{};
        }));
    }

    // The bytes of an array that an arena gave and that the program wrote, and the
    // bytes of all arrays at the end of the arena.
    void add_array(std::uint64_t bytes) noexcept { add_live_(bytes); }
    void end_arrays(std::uint64_t bytes) noexcept { live_ -= bytes; }

    // Reads the process while blocks stand.  Each byte of each live block has its
    // write, so the resident memory holds them all.
    void read_standing() noexcept {
        if (pass_ != Pass::memory) return;
        Reading const now = read_process();
        if (now.resident < live_)
            ::fixy::fatal("the kernel gives {} resident bytes, and {} written bytes are live", now.resident, live_);
        keep_most_(now);
    }

    // Reads the process after the last give, and gives the values.  A cell whose
    // live bytes are not the total of its name ends the bench.
    [[nodiscard]] Counts finish(ByteCount total) noexcept {
        if (live_ != 0 || live_peak_ != total.raw())
            ::fixy::fatal("a cell of {} bytes had {} live bytes at its peak and {} at its end", total.raw(), live_peak_,
                          live_);
        if (pass_ != Pass::memory) return Counts{.instructions = counter_.finish()};
        Reading const end = read_process();
        keep_most_(end);
        return Counts{.peak = most_.resident - base_.resident,
                      .mapped_peak = most_.mapped - base_.mapped,
                      .live_peak = live_peak_,
                      .held = ::fixy::saturating_sub(end.resident, base_.resident),
                      .faults = end.faults - base_.faults,
                      .mappings = most_.mappings - base_.mappings};
    }

private:
    void add_live_(std::uint64_t bytes) noexcept {
        live_ += bytes;
        live_peak_ = ::fixy::max(live_peak_, live_);
    }

    void keep_most_(Reading const& now) noexcept {
        most_.resident = ::fixy::max(most_.resident, now.resident);
        most_.mapped = ::fixy::max(most_.mapped, now.mapped);
        most_.mappings = ::fixy::max(most_.mappings, now.mappings);
    }

    Pass pass_ = Pass::memory;
    InstructionCounter counter_{};
    Reading base_{};
    Reading most_{};
    std::uint64_t live_ = 0;
    std::uint64_t live_peak_ = 0;
};

// ── Work ───────────────────────────────────────────────────────────────

// The slots of the blocks that a cell holds, in four rows of 1 MiB.  The rows are
// blocks of the allocator, and they stand from before the base to the end.  They
// start the root, and each cell has the same rows, so each cell has the same
// base.  A table of one block would be a large block, which pays the start of the
// large blocks before the base and hides it.  The cell of start_root holds no
// block in a slot, and it has no rows.  The owner is the thread of the cell.
class Held final {
public:
    explicit Held(Pattern pattern) noexcept
        : rows_{make_row_(pattern), make_row_(pattern), make_row_(pattern), make_row_(pattern)} {}

    // Puts a block into the slot of the position, and gives the block that the
    // slot held.  The row leaves the table for the exchange, because an array
    // lends no element that a body writes.
    [[nodiscard]] ::fixy::Option<Block> exchange(std::size_t position, ::fixy::Option<Block> block) noexcept {
        RowIndex const index = RowIndex::check(position / kRowSlots).expect("a cell holds at most kMostHeld blocks");
        Slots slots = rows_.exchange(index, Row{}).expect("each row stands in the table between two exchanges");
        ::fixy::Option<Block> before = slots.exchange(position % kRowSlots, std::move(block));
        rows_.set(index, Row::some(std::move(slots)));
        return before;
    }

private:
    using Slots = ::fixy::HeapArray<::fixy::Option<Block>>;
    using Row = ::fixy::Option<Slots>;

    static constexpr std::size_t kRows = 4;
    static constexpr std::size_t kRowSlots = kMostHeld / kRows;
    using RowIndex = ::fixy::Index<kRows>;

    [[nodiscard]] static Row make_row_(Pattern pattern) noexcept {
        if (pattern == Pattern::start_root) return Row{};
        return Row::some(::fixy::mint_heap_array_with<::fixy::Option<Block>>(
            kCtx.cap().alloc,
            ::fixy::HeapCount<::fixy::Option<Block>>::expect_fits(kRowSlots, "a row of the table of the held blocks"),
            [](std::size_t) noexcept { return ::fixy::Option<Block>{}; }));
    }

    ::fixy::FixedArray<Row, kRows> rows_;
};

// The rounds of a pattern: enough for a steady state, and few for a block of
// many bytes.
[[nodiscard]] std::size_t rounds_of(Cell const& cell) noexcept {
    switch (cell.pattern) {
        case Pattern::pair:
        case Pattern::pair_zeroed:
        case Pattern::pair_aligned_64:
        case Pattern::pair_aligned_4096:
        case Pattern::pair_aligned_2097152:
            // The first round takes new memory, so three rounds are the least count
            // whose median is a round that takes the memory again.
            return hold_between(3, 4 * kGibibyte / cell.size.raw(), 4096);
        case Pattern::rolling:
        case Pattern::mix:
        case Pattern::mix_rest:
            return hold_between(128, 8 * kGibibyte / cell.size.raw(), 8192);
        case Pattern::start_root:
        case Pattern::fresh:
        case Pattern::phase_rest:
            return 1;
        case Pattern::small_last:
            return 2;
        case Pattern::phase:
            return cell.size.raw() <= kSmallBytes ? 2 : 4;
        case Pattern::small_first:
        case Pattern::three_sizes:
        case Pattern::doubling:
        case Pattern::survivors:
        case Pattern::arena:
            return 4;
        // The threads in turns have stages and no rounds, and a program has its own.
        case Pattern::phase_work:
        case Pattern::mix_work:
        case Pattern::program_resnet_same_size:
        case Pattern::program_resnet_new_sizes:
        case Pattern::program_gpt2_same_length:
        case Pattern::program_gpt2_new_lengths:
        case Pattern::program_bert_new_lengths:
        default:
            break;
    }
    ::fixy::unreachable();
}

// True for a pattern whose rounds each take blocks until the total stands.
[[nodiscard]] constexpr bool fills_each_round(Pattern pattern) noexcept {
    return pattern == Pattern::phase || pattern == Pattern::small_last || pattern == Pattern::three_sizes;
}

// True for a pattern whose blocks are mostly small ones of kSmallBytes.
[[nodiscard]] constexpr bool has_small_blocks(Pattern pattern) noexcept {
    return pattern == Pattern::small_first || pattern == Pattern::small_last || pattern == Pattern::survivors;
}

// The takes of a cell: all of them for one size and for three sizes, and those
// of the small blocks for two sizes.
[[nodiscard]] std::uint64_t takes_of(Cell const& cell) noexcept {
    std::uint64_t const blocks = cell.total.raw() / (has_small_blocks(cell.pattern) ? kSmallBytes : cell.size.raw());
    std::uint64_t const quarters = cell.pattern == Pattern::three_sizes ? 7 : 4;
    return blocks * quarters / 4 * (fills_each_round(cell.pattern) ? rounds_of(cell) : 1) + rounds_of(cell);
}

// The cell whose instructions stand for a cell: the same pattern and the same
// sizes, with at most kMostCounted blocks, or half of them for blocks of less than
// 1 KiB.  Each count of the part is in the noise of the one of the whole cell.  A
// list that doubles has few blocks, and its total follows from its steps, so that
// cell stays whole.
[[nodiscard]] Cell counted_part(Cell const& cell) noexcept {
    if (cell.pattern == Pattern::doubling) return cell;
    std::size_t const smallest = has_small_blocks(cell.pattern) ? kSmallBytes : cell.size.raw();
    std::size_t const blocks = smallest < kKibibyte ? kMostCounted / 2 : kMostCounted;
    Cell part = cell;
    part.total = ByteCount{::fixy::min(cell.total.raw(), ::fixy::strict_mul(smallest, blocks))};
    return part;
}

// The least count of the readings of a cell with at least as many rounds.  Such
// a cell reads less than two times this count.
constexpr std::size_t kReadings = 64;

// True for the rounds that a cell reads: the first one, and then one after each
// fixed count of rounds.
[[nodiscard]] constexpr bool is_read_round(std::size_t round, std::size_t rounds) noexcept {
    return round % ::fixy::max(std::size_t{1}, rounds / kReadings) == 0;
}

// The work of one cell.  The owner is the thread of the cell.
class Runner final {
public:
    Runner(Cell const& cell, Pass pass) noexcept
        : cell_{cell}, purger_{make_purger_(cell.pattern)}, meter_{cell, pass}, held_{cell.pattern} {}

    Runner(Runner const&) = delete("a runner holds the blocks of its cell");
    Runner(Runner&&) = delete("a runner holds the blocks of its cell");
    Runner& operator=(Runner const&) = delete("a runner holds the blocks of its cell");
    Runner& operator=(Runner&&) = delete("a runner holds the blocks of its cell");
    ~Runner() = default;

    // Runs the pattern of the cell between the two ends of the meter.
    [[nodiscard]] Counts run() noexcept {
        meter_.start();
        run_pattern_();
        return meter_.finish(cell_.total);
    }

private:
    void run_pattern_() noexcept {
        std::size_t const size = cell_.size.raw();
        switch (cell_.pattern) {
            case Pattern::start_root:
            case Pattern::pair:
            case Pattern::pair_zeroed:
                return run_pairs_<kNatural>();
            case Pattern::pair_aligned_64:
                return run_pairs_<64>();
            case Pattern::pair_aligned_4096:
                return run_pairs_<4096>();
            case Pattern::pair_aligned_2097152:
                return run_pairs_<2097152>();
            case Pattern::fresh:
            case Pattern::phase:
                return run_phases_(size);
            case Pattern::small_first:
                run_phase_(kSmallBytes, cell_.total.raw());
                return run_phases_(size);
            case Pattern::small_last:
                run_phase_(size, cell_.total.raw());
                return run_phases_(kSmallBytes);
            case Pattern::three_sizes:
                return run_three_sizes_();
            case Pattern::doubling:
                return run_doubling_();
            case Pattern::rolling:
                return run_rolling_();
            case Pattern::survivors:
                return run_survivors_();
            case Pattern::mix:
                return run_mix_();
            case Pattern::arena:
                return run_arena_();
            case Pattern::phase_rest:
                run_phases_(size);
                return rest_();
            case Pattern::mix_rest:
                run_mix_();
                return rest_();
            // The threads in turns and the programs have runners of their own
            // (run_in_turns, run_program).
            case Pattern::phase_work:
            case Pattern::mix_work:
            case Pattern::program_resnet_same_size:
            case Pattern::program_resnet_new_sizes:
            case Pattern::program_gpt2_same_length:
            case Pattern::program_gpt2_new_lengths:
            case Pattern::program_bert_new_lengths:
            default:
                break;
        }
        ::fixy::unreachable();
    }

    // One written block.
    [[nodiscard]] Block take_(std::size_t bytes) noexcept { return meter_.write(meter_.take(block_bytes(bytes))); }

    void keep_(std::size_t position, Block block) noexcept {
        if (held_.exchange(position, ::fixy::Option<Block>::some(std::move(block))).is_some())
            ::fixy::fatal("a pattern keeps a block only in an empty slot");
    }

    [[nodiscard]] Block release_(std::size_t position) noexcept {
        return held_.exchange(position, ::fixy::Option<Block>{}).expect("a pattern gives only a block that it holds");
    }

    // Takes blocks of the size until the bytes stand from the slot first on,
    // and gives them back in the order of the takes.
    void run_phase_(std::size_t size, std::size_t bytes, std::size_t first = 0) noexcept {
        std::size_t const count = bytes / size;
        for (std::size_t position = 0; position < count; ++position)
            keep_(first + position, take_(size));
        meter_.read_standing();
        for (std::size_t position = 0; position < count; ++position)
            meter_.give(release_(first + position));
    }

    void run_phases_(std::size_t size) noexcept {
        for (std::size_t round = 0; round < rounds_of(cell_); ++round)
            run_phase_(size, cell_.total.raw());
    }

    template <std::size_t Align>
    void run_pairs_() noexcept {
        ::fixy::BlockBytes<Align> const bytes =
            ::fixy::BlockBytes<Align>::check(cell_.size.raw()).expect("each size of the table is the size of a block");
        bool const is_zeroed = cell_.pattern == Pattern::pair_zeroed;
        std::size_t const rounds = rounds_of(cell_);
        for (std::size_t round = 0; round < rounds; ++round) {
            ::foundation::AlignedBytes<Align> block =
                is_zeroed ? meter_.write(meter_.take_zeroed(bytes)) : meter_.write(meter_.take(bytes));
            if (is_read_round(round, rounds)) meter_.read_standing();
            meter_.give(std::move(block));
        }
    }

    void run_three_sizes_() noexcept {
        for (std::size_t round = 0; round < rounds_of(cell_); ++round) {
            for (std::size_t scale = 1; scale <= 4; scale *= 2)
                run_phase_(cell_.size.raw() * scale, cell_.total.raw());
        }
    }

    void run_doubling_() noexcept {
        std::size_t const largest = cell_.total.raw() / 3 * 2;
        for (std::size_t round = 0; round < rounds_of(cell_); ++round) {
            Block list = take_(cell_.size.raw());
            for (std::size_t bytes = cell_.size.raw() * 2; bytes <= largest; bytes *= 2) {
                Block next = take_(bytes);
                ::foundation::core::copy(next.view().window(0, list.size()).expect("the new list holds the old one"),
                                         ::fixy::View<std::uint8_t const>{list.view()})
                    .expect("the window has the bytes of the old list");
                meter_.read_standing();
                meter_.give(std::move(list));
                list = std::move(next);
            }
            meter_.give(std::move(list));
        }
    }

    void run_rolling_() noexcept {
        std::size_t const size = cell_.size.raw();
        std::size_t const rounds = rounds_of(cell_);
        // The new block of a step is the last one of the total.
        std::size_t const standing = cell_.total.raw() / size - 1;
        for (std::size_t position = 0; position < standing; ++position)
            keep_(position, take_(size));
        for (std::size_t round = 0; round < rounds; ++round) {
            std::size_t const oldest = round % standing;
            Block next = take_(size);
            if (is_read_round(round, rounds)) meter_.read_standing();
            meter_.give(release_(oldest));
            keep_(oldest, std::move(next));
        }
        for (std::size_t position = 0; position < standing; ++position)
            meter_.give(release_(position));
    }

    void run_survivors_() noexcept {
        constexpr std::size_t kStride = 64;
        std::size_t const count = cell_.total.raw() / kSmallBytes;
        for (std::size_t position = 0; position < count; ++position)
            keep_(position, take_(kSmallBytes));
        meter_.read_standing();
        // Each 64th block stays, at the front of the table.
        std::size_t staying = 0;
        for (std::size_t position = 0; position < count; ++position) {
            if (position % kStride != 0) {
                meter_.give(release_(position));
            } else {
                if (staying != position) keep_(staying, release_(position));
                ++staying;
            }
        }
        for (std::size_t round = 0; round < rounds_of(cell_); ++round)
            run_phase_(cell_.size.raw(), cell_.total.raw() - staying * kSmallBytes, staying);
        for (std::size_t position = 0; position < staying; ++position)
            meter_.give(release_(position));
    }

    // The slots and the counted calls of the cell, for the blocks of a mix.
    struct CountedPlace final {
        Runner& runner;

        [[nodiscard]] Block take(std::size_t bytes) const noexcept { return runner.take_(bytes); }
        void keep(std::size_t position, Block block) const noexcept { runner.keep_(position, std::move(block)); }
        [[nodiscard]] Block release(std::size_t position) const noexcept { return runner.release_(position); }
        void give(Block block) const noexcept { runner.meter_.give(std::move(block)); }
    };

    void run_mix_() noexcept {
        CountedPlace const place{*this};
        std::size_t const rounds = rounds_of(cell_);
        MixedBlocks mix{cell_.total.raw(), 0};
        mix.fill(place);
        meter_.read_standing();
        for (std::size_t round = 0; round < rounds; ++round) {
            mix.turn_over(place);
            if (is_read_round(round, rounds)) meter_.read_standing();
        }
        mix.empty(place);
    }

    // The arena writes each word of an array when it gives the array.
    void run_arena_() noexcept {
        constexpr ::fixy::Quantity<::fixy::unit::Byte, std::size_t> kFirstBlock{64 * kKibibyte};
        std::size_t const words = cell_.size.raw() / sizeof(std::uint64_t);
        for (std::size_t round = 0; round < rounds_of(cell_); ++round) {
            ::fixy::with_bump_arena(kCtx.cap().alloc, kFirstBlock, [this, words](auto& arena) noexcept {
                for (std::size_t given = 0; given < cell_.total.raw(); given += cell_.size.raw()) {
                    bench::do_not_optimize(arena.array(kCtx.cap().alloc, words, std::uint64_t{1}));
                    bench::clobber_memory();
                    meter_.add_array(cell_.size.raw());
                }
                meter_.read_standing();
            });
            meter_.end_arrays(cell_.total.raw());
        }
    }

    // Two periods of the purge of the host, with no wait for their time.  A program that
    // sleeps for them has the same memory after them.
    void rest_() noexcept {
        ::fixy::Box<::fixy::pages::HostChunkPurger> purger =
            purger_.take().expect("no other purger of the host lives in the program");
        static_cast<void>(purger->trim(kCtx));
    }

    using Purger = ::fixy::Option<::fixy::Box<::fixy::pages::HostChunkPurger>>;

    // The purger of a cell with a rest.  Its Box is a block of the allocator, so it stands
    // from before the base to the end.
    [[nodiscard]] static Purger make_purger_(Pattern pattern) noexcept {
        if (!has_rest(pattern)) return Purger{};
        return ::fixy::pages::mint_host_chunk_purger(kCtx, ::fixy::pages::kHostChunkDecay);
    }

    Cell cell_{};
    Purger purger_{};
    Meter meter_;
    Held held_;
};

// ── System calls ───────────────────────────────────────────────────────

// The longest wait for each other process of a cell, and for each traced child.
constexpr ::fixy::process::WaitLimit kLongestWait{600000};

// The arguments that ask this program for one part of a cell alone.
constexpr ::fixy::TextView kCallsArgument{"--calls"};
constexpr ::fixy::TextView kInstructionsArgument{"--instructions"};

// Prints the instructions of a take, of a give and of a round of a cell, or the text
// with the cell and the reason when it has none.
[[nodiscard]] int print_instructions(Cell const& cell) noexcept {
    Counts const counts = Runner{counted_part(cell), Pass::instructions}.run();
    return counts.instructions.match(
        [](Instructions const& found) noexcept {
            bench::print("{} {} {}\n", found.take, found.give, found.round);
            return 0;
        },
        [&cell](NoCount reason) noexcept {
            CellName const name = name_of(cell);
            bench::print("the instructions of the cell {} are absent, because {}\n", name.view(), text_of(reason));
            return kSkipped;
        });
}

// The system calls of a traced child that makes the table of the cell, and that
// runs its work when does_work is true.  A host that refuses the trace gives no
// value.
[[nodiscard]] ::fixy::Option<std::uint64_t> trace_calls(Cell const& cell, bool does_work) noexcept {
    auto body = [cell, does_work]() noexcept {
        Runner runner{cell, Pass::calls};
        if (does_work) static_cast<void>(runner.run());
    };
    std::uint64_t entries = 0;
    auto const count_entry = [&entries](::fixy::process::SyscallStop const& stop) noexcept {
        stop.match([&entries](::fixy::process::SyscallEntry const&) noexcept { ++entries; },
                   [](::fixy::process::SyscallExit const&) noexcept {});
    };
    return ::fixy::process::spawn_traced_child(kCtx, ::fixy::process::TracedMemory::sealed, std::move(body))
        .match(
            [&entries, &count_entry](::fixy::process::TracedChild child) noexcept {
                ::fixy::process::ChildReport const report =
                    ::fixy::process::trace_within(std::move(child), kLongestWait, count_entry)
                        .expect("the bench traces its own child to the end");
                if (!report.is_exit_with(0)) ::fixy::fatal("the traced child failed:\n{}", report.output());
                return ::fixy::some(entries);
            },
            [](os::Errno) noexcept { return ::fixy::Option<std::uint64_t>{}; });
}

// Prints the system calls of the work of a cell: the calls of a child that does
// the work, without those of a child that only makes the table.
[[nodiscard]] int print_calls(Cell const& cell) noexcept {
    ::fixy::Option<std::uint64_t> with_work = trace_calls(cell, true);
    ::fixy::Option<std::uint64_t> with_table = trace_calls(cell, false);
    if (with_work.is_none() || with_table.is_none()) return kSkipped;
    std::uint64_t const all = std::move(with_work).expect("the test above found a count");
    std::uint64_t const table = std::move(with_table).expect("the test above found a count");
    bench::print("{}\n", ::fixy::strict_sub(all, table));
    return 0;
}

// ── Processes of a cell ────────────────────────────────────────────────

// Starts this program again with an option and the name of a cell.  A new process
// has no root of the allocator, as this one had none at its start.  It has the
// CPUs and the memory policy of this process.
[[nodiscard]] ::fixy::process::ProgramChild start_self(::fixy::TextView option, Cell const& cell) noexcept {
    CellName const name = name_of(cell);
    ::fixy::process::ProgramArguments arguments{};
    for (::fixy::TextView const argument : ::fixy::FixedArray<::fixy::TextView, 2>{option, name.view()})
        arguments.append(argument).expect("the two arguments fit their list");
    os::RootSet const roots =
        ::fixy::fs::mint_root_set(::fixy::InitLoadCtx{eff::testing::init()}, ::fixy::fs::RootPlan{});
    ::fixy::process::ProgramPath const self =
        ::fixy::sanitize_absolute_path(
            ::fixy::mint_tagged<::fixy::tags::source::External>(::fixy::TextView{"/proc/self/exe"}))
            .expect("the path of the program is a sanitized path");
    return ::fixy::process::start_program(kCtx, roots.ref(), self, arguments, ::fixy::process::ProgramEnvironment{})
        .expect("the bench starts itself");
}

[[nodiscard]] ::fixy::process::ChildReport wait_for(::fixy::process::ProgramChild child) noexcept {
    return ::fixy::process::wait_program_within(std::move(child), kLongestWait)
        .expect("the bench waits for its own process");
}

// The end of the process that counts the instructions of a cell: the counts, no
// counts for a reason of NoCount, or a failure.
struct InstructionsAnswer final {
    ::fixy::Option<Instructions> found{};
    bool has_failed = false;
    ::fixy::FixedArray<std::uint8_t, 7> pad{};
};

// The three counts that print_instructions writes.
[[nodiscard]] Instructions parse_instructions(::fixy::TextView text) noexcept {
    auto const next_number = [&text]() noexcept {
        std::uint64_t const number =
            bench::detail::leading_number(text).expect("the process prints three counts of instructions");
        std::size_t const blank = ::fixy::find(text, ' ').value_or(text.size());
        text = crucible::warden::detail::text_suffix(text, ::fixy::min(blank + 1, text.size()));
        return number;
    };
    std::uint64_t const take = next_number();
    std::uint64_t const give = next_number();
    return Instructions{.take = take, .give = give, .round = next_number()};
}

// Waits for the process that counts the instructions of a cell.
[[nodiscard]] InstructionsAnswer read_instructions(::fixy::process::ProgramChild child) noexcept {
    ::fixy::process::ChildReport const report = wait_for(std::move(child));
    if (report.is_exit_with(kSkipped)) {
        ::fixy::report(::fixy::Sink::Err, "{}", report.output());
        return InstructionsAnswer{};
    }
    if (!report.is_exit_with(0)) {
        ::fixy::report(::fixy::Sink::Err, "the process that counts the instructions failed:\n{}", report.output());
        return InstructionsAnswer{.has_failed = true};
    }
    return InstructionsAnswer{.found = ::fixy::some(parse_instructions(report.output()))};
}

// The end of the process that counts the system calls of a cell: the count, no
// count from a host that refuses the trace, or a failure.
struct CallsAnswer final {
    ::fixy::Option<std::uint64_t> calls{};
    bool has_failed = false;
    ::fixy::FixedArray<std::uint8_t, 7> pad{};
};

// Waits for the process that counts the system calls of a cell.
[[nodiscard]] CallsAnswer read_calls(::fixy::process::ProgramChild child) noexcept {
    ::fixy::process::ChildReport const report = wait_for(std::move(child));
    if (report.is_exit_with(kSkipped)) {
        ::fixy::report(::fixy::Sink::Err, "the host lets no process trace its child, so the system calls are absent\n");
        return CallsAnswer{};
    }
    if (!report.is_exit_with(0)) {
        ::fixy::report(::fixy::Sink::Err, "the process that counts the system calls failed:\n{}", report.output());
        return CallsAnswer{.has_failed = true};
    }
    std::uint64_t const calls =
        bench::detail::leading_number(report.output()).expect("the process prints the count of the system calls");
    return CallsAnswer{.calls = ::fixy::some(calls)};
}

// ── Record ─────────────────────────────────────────────────────────────

// The most memory that a cell takes, for a tool that runs cells side by side.
// The factors are rounded up from a run of each cell: a pattern with two sizes
// keeps the memory of the first one while it takes the second one.  Each of the
// three processes of a cell takes at most this memory at the same time.
[[nodiscard]] std::uint64_t memory_of(Cell const& cell) noexcept {
    // The cell of a program writes no byte of a block.
    if (replays_program(cell.pattern)) return 128 * kMebibyte;
    // The threads in turns have one process.
    if (runs_in_turns(cell.pattern)) return 3 * cell.total.raw();
    std::uint64_t quarters = 5;
    if (cell.pattern == Pattern::three_sizes) quarters = 14;
    if (cell.pattern == Pattern::small_first || cell.pattern == Pattern::small_last
        || cell.pattern == Pattern::survivors || cell.pattern == Pattern::mix || cell.pattern == Pattern::mix_rest
        || cell.pattern == Pattern::arena)
        quarters = 9;
    return 3 * (cell.total.raw() / 4 * quarters + 128 * kMebibyte);
}

// The expected tenths of a second of a cell, rounded up: the longer one of its
// work and of the reads of the counter, because its processes run at the same
// time.  The work is the first write of each page and the writes of the rounds.
// The allocator keeps no span of more than 1 GiB, so each round of such a block
// writes new pages.
[[nodiscard]] std::uint64_t tenths_of(Cell const& cell) noexcept {
    constexpr std::uint64_t kFirstWrites = 140 * kMebibyte;
    constexpr std::uint64_t kWrites = kGibibyte;
    constexpr std::uint64_t kCountedPairs = 7000;
    if (replays_program(cell.pattern)) return 1;
    // From a run of each cell with 8 threads in turns.
    if (runs_in_turns(cell.pattern)) return cell.pattern == Pattern::mix_work ? 12 : 5;
    std::uint64_t const written = cell.size.raw() * rounds_of(cell);
    std::uint64_t const fresh = cell.size.raw() > kGibibyte ? written : cell.total.raw();
    std::uint64_t const counted = has_instructions(cell.pattern) ? takes_of(counted_part(cell)) : 0;
    return 1 + ::fixy::max(fresh / kFirstWrites + written / kWrites, counted / kCountedPairs);
}

// The start of each line of JSON.  Each cell has the plain host.
void print_head(Cell const& cell) noexcept {
    CellName const name = name_of(cell);
    CellName const family = family_of(cell);
    bench::print("{{\"cell\": \"{}\", \"family\": \"{}\", \"host\": \"plain\", ", name.view(), family.view());
}

[[nodiscard]] int print_list() noexcept {
    for (Cell const& cell : kCells) {
        print_head(cell);
        // One thread of a cell in turns runs at a time.
        bool const has_three_processes = has_instructions(cell.pattern) && !runs_in_turns(cell.pattern);
        bench::print("\"seconds\": {}.{}, \"bytes\": {}, \"threads\": {}}}\n", tenths_of(cell) / 10,
                     tenths_of(cell) % 10, memory_of(cell), has_three_processes ? 3 : 1);
    }
    return 0;
}

// True when the host gives large pages on request alone: the mode of the host is
// madvise, and no size has the mode always for itself.
[[nodiscard]] bool gives_large_pages_on_request() noexcept {
    bool const is_mode_on_request = ::fixy::pages::read_thp_mode(kCtx).is_ok_and(
        [](::fixy::pages::ThpMode mode) noexcept { return mode == ::fixy::pages::ThpMode::madvise; });
    if (!is_mode_on_request) return false;
    for (std::uint64_t kibibytes = 8; kibibytes <= kGibibyte / kKibibyte; kibibytes *= 2) {
        os::AbsolutePathText<96> path{"/sys/kernel/mm/transparent_hugepage/hugepages-"};
        path.append_decimal(kibibytes).expect("the size of a page fits its path");
        path.append(::fixy::TextView{"kB/enabled"}).expect("the path of a mode fits its text");
        ::fixy::FixedText<64> mode{};
        // A kernel has no file for a size that it cannot give.
        if (os::read_file(kCtx.cap().io, kCtx.cap().block, path.c_text(), mode).is_err()) continue;
        if (::fixy::find(mode.view(), ::fixy::TextView{"[always]"}).is_some()) return false;
    }
    return true;
}

// True when the process has no soft limit of its address space.
[[nodiscard]] bool has_free_address_space() noexcept {
    constexpr ::fixy::TextView kLimit{"Max address space"};
    ::fixy::FixedText<4096> const limits = read_text<4096>("/proc/self/limits");
    std::size_t const start = ::fixy::find(limits.view(), kLimit).expect("the kernel gives each limit of a process");
    ::fixy::TextView const soft = crucible::warden::detail::trim_blanks(
        crucible::warden::detail::text_suffix(limits.view(), start + kLimit.size()));
    return ::fixy::starts_with(soft, ::fixy::TextView{"unlimited"});
}

// The reason that the host cannot run a cell, or no value.
[[nodiscard]] ::fixy::Option<::fixy::TextView> refusal_of(Cell const& cell) noexcept {
    using Reason = ::fixy::Option<::fixy::TextView>;
    ::fixy::FixedText<8192> const memory = read_text<8192>("/proc/meminfo");
    if (bytes_of_line(memory.view(), "MemTotal:") < memory_of(cell))
        return Reason::some("the host has less memory than the cell takes");
    if (!gives_large_pages_on_request()) return Reason::some("the host does not give large pages on request only");
    if (!has_free_address_space()) return Reason::some("the process has a limit of its address space");
    if (!stay_on_one_node()) return Reason::some("the host does not name the CPUs of the node of the program");
    return ::fixy::none;
}

// Prints the record of a cell from its three parts, and gives the exit code.
[[nodiscard]] int print_record(Cell const& cell, Counts const& counts, InstructionsAnswer const& instructions,
                               CallsAnswer const& answer) noexcept {
    if (instructions.has_failed || answer.has_failed) return 1;
    print_head(cell);
    bench::print("\"memory\": {{\"peak\": {}, \"mapped_peak\": {}, \"live_peak\": {}, \"held_0s\": {}}}, ", counts.peak,
                 counts.mapped_peak, counts.live_peak, counts.held);
    bench::print("\"work\": {{\"faults\": {}, \"mappings\": {}", counts.faults, counts.mappings);
    answer.calls.match([](std::uint64_t calls) noexcept { bench::print(", \"system_calls\": {}", calls); },
                       []() noexcept {});
    instructions.found.match(
        [medians = cell.medians](Instructions const& found) noexcept {
            if (medians == Medians::given)
                bench::print(", \"take_instructions\": {}, \"give_instructions\": {}", found.take, found.give);
            bench::print(", \"round_instructions\": {}.{}{}", found.round / 100, found.round / 10 % 10,
                         found.round % 10);
        },
        []() noexcept {});
    bench::print("}}}}\n");
    return 0;
}

// Prints the record of a cell of threads in turns (bench_alloc_cells_turns.cpp).
[[nodiscard]] int print_turns(Cell const& cell, TurnCounts const& counts) noexcept {
    print_head(cell);
    bench::print("\"memory\": {{\"peak\": {}, \"mapped_peak\": {}, \"live_peak\": {}, \"held_0s\": {}, ", counts.peak,
                 counts.mapped_peak, counts.live_peak, counts.held_0s);
    bench::print("\"held_1s\": {}, \"held_5s\": {}, \"held_10s\": {}}}, ", counts.held_1s, counts.held_5s,
                 counts.held_10s);
    bench::print("\"work\": {{\"faults\": {}, \"mappings\": {}}}}}\n", counts.faults, counts.mappings);
    return 0;
}

// Prints the record of the cell of a program (bench_alloc_cells_programs.cpp).
[[nodiscard]] int print_program(Cell const& cell, ProgramCounts const& counts) noexcept {
    print_head(cell);
    bench::print("\"memory\": {{\"peak\": {}, \"mapped_peak\": {}, \"live_peak\": {}}}, ", counts.peak,
                 counts.mapped_peak, counts.live_peak);
    bench::print("\"work\": {{\"mappings\": {}}}}}\n", counts.mappings);
    return 0;
}

// Runs a cell and prints its record.
[[nodiscard]] int run_cell(Cell const& cell) noexcept {
    ::fixy::Option<::fixy::TextView> refusal = refusal_of(cell);
    if (refusal.is_some()) {
        ::fixy::report(::fixy::Sink::Err, "the cell does not run: {}\n",
                       std::move(refusal).expect("the test above found a reason"));
        return kSkipped;
    }
    if (runs_in_turns(cell.pattern)) return print_turns(cell, run_in_turns(cell));
    if (replays_program(cell.pattern)) return print_program(cell, run_program(cell));
    if (!has_instructions(cell.pattern)) {
        // The start of a child makes the written pages of this process copy on
        // write, which start_root counts as page faults.  So the child comes last.
        Counts const counts = Runner{cell, Pass::memory}.run();
        return print_record(cell, counts, InstructionsAnswer{}, read_calls(start_self(kCallsArgument, cell)));
    }
    // The three processes run at the same time.  Each one has its own memory and
    // its own counts, so no value sees another process.
    ::fixy::process::ProgramChild calls = start_self(kCallsArgument, cell);
    ::fixy::process::ProgramChild instructions = start_self(kInstructionsArgument, cell);
    Counts const counts = Runner{cell, Pass::memory}.run();
    InstructionsAnswer const counted = read_instructions(std::move(instructions));
    return print_record(cell, counts, counted, read_calls(std::move(calls)));
}

[[nodiscard]] int refuse_arguments(::fixy::TextView reason) noexcept {
    ::fixy::report(::fixy::Sink::Err,
                   "{}\nusage: bench_alloc_cells --list, or bench_alloc_cells --cell NAME --counts\n", reason);
    return kUsage;
}

[[nodiscard]] int run_bench(::fixy::os::Args const& arguments) noexcept {
    auto const argument = [&arguments](std::size_t position) noexcept {
        if (position >= arguments.size()) return ::fixy::TextView{};
        return arguments.get(position).expect("the position is below the count of the arguments").view();
    };
    if (arguments.size() == 1) return print_list();
    bool has_counts = false;
    ::fixy::TextView part{};
    ::fixy::TextView name{};
    for (std::size_t position = 1; position < arguments.size(); ++position) {
        if (argument(position) == "--list") return print_list();
        if (argument(position) == "--counts") {
            has_counts = true;
        } else if (argument(position) == "--cell") {
            name = argument(++position);
        } else if (argument(position) == kCallsArgument || argument(position) == kInstructionsArgument) {
            part = argument(position);
            name = argument(++position);
        } else {
            return refuse_arguments("an argument has no meaning");
        }
    }
    if (has_counts == (part.size() != 0)) return refuse_arguments("a cell runs only with --counts");
    ::fixy::Option<Cell> found = cell_named(name);
    if (found.is_none()) return refuse_arguments("the table has no cell of this name");
    Cell const cell = std::move(found).expect("the test above found the cell");
    if (part.size() != 0 && (runs_in_turns(cell.pattern) || replays_program(cell.pattern)))
        return refuse_arguments("a cell of threads in turns or of a program has no such part");
    if (part == kCallsArgument) return print_calls(cell);
    if (part == kInstructionsArgument) return print_instructions(cell);
    return run_cell(cell);
}

}  // namespace

}  // namespace alloc_cells

int main() { return alloc_cells::run_bench(::fixy::os::args()); }
