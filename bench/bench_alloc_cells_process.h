#pragma once

// The parts that the source files of bench_alloc_cells and bench_alloc_memory share: the
// context and the block of a cell, the node of the process, its readings, and the draws
// of a mix.
//
//   stay_on_one_node()   keeps the process on the node where it starts
//   read_process()   the resident memory, the address space, the mappings and the
//                    page faults of the process
//   Draws            the random words of a pattern
//   MixedBlocks      the blocks of the pattern mix
//
// Two source files
//   bench_alloc_cells.cpp counts the instructions of each take and each give between
//   two reads of a counter.  The compiler weighs all callers of a function in one
//   file, so a further caller there can move code into that count.  The threads in
//   turns have no such count, so their work stands in bench_alloc_cells_turns.cpp.

#include <crucible/warden/CpuTopology.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/CpuList.h>
#include <fixy/os/FileLines.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/Sched.h>
#include <foundation/AlignedBytes.h>
#include <foundation/core/Philox.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_alloc_cells_table.h"
#include "bench_harness.h"

namespace alloc_cells {

namespace eff = ::foundation::effects;
namespace os = ::foundation::os;

inline constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

// The alignment of each block that states no other one.
inline constexpr std::size_t kNatural = 16;

using Block = ::foundation::AlignedBytes<kNatural>;

[[nodiscard]] inline ::fixy::BlockBytes<kNatural> block_bytes(std::size_t bytes) noexcept {
    return ::fixy::BlockBytes<kNatural>::check(bytes).expect("each size of the table is the size of a block");
}

// ── Node of a cell ─────────────────────────────────────────────────────

// The CPUs of a node that the process can run on, or the empty set when the host
// names none.
[[nodiscard]] inline ::fixy::AffinityMask read_cpus_of(::fixy::NumaNodeId node) noexcept {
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

// Keeps the calling thread, and each thread and process that it starts, on the node
// of the calling CPU.  Gives false when the host does not name that node or its CPUs.
[[nodiscard]] inline bool stay_on_one_node() noexcept {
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

// ── Readings of the process ────────────────────────────────────────────

// A text of a file of procfs that does not read ends the bench, because a cell
// with no reading has no value.
template <std::size_t Capacity>
[[nodiscard]] ::fixy::FixedText<Capacity> read_text(os::AbsoluteCText path) noexcept {
    ::fixy::FixedText<Capacity> text{};
    static_cast<void>(os::read_file(kCtx.cap().io, kCtx.cap().block, path, text)
                          .expect("the bench reads the files of its own process"));
    return text;
}

// The bytes of a line of KiB of a file of procfs.
[[nodiscard]] inline std::uint64_t bytes_of_line(::fixy::TextView text, ::fixy::TextView key) noexcept {
    return bench::detail::leading_number(bench::detail::value_of_line(text, key))
               .expect("the kernel gives each line that the bench reads")
         * kKibibyte;
}

// The resident memory that the allocator can take (the memory).  Complexity:
// linear in the mapped pages.
[[nodiscard]] inline std::uint64_t read_resident() noexcept {
    ::fixy::FixedText<2048> const text = read_text<2048>("/proc/self/smaps_rollup");
    return bytes_of_line(text.view(), "Anonymous:") + bytes_of_line(text.view(), "Private_Hugetlb:")
         + bytes_of_line(text.view(), "Swap:");
}

// The count of the mappings of the process.  Complexity: linear in them.
[[nodiscard]] inline std::uint64_t count_mappings() noexcept {
    std::uint64_t count = 0;
    auto count_line = [&count](::fixy::TextView) noexcept {
        ++count;
        return os::Visit::proceed;
    };
    ::fixy::os::FileLinesRead const lines =
        ::fixy::os::for_each_file_line<512>(kCtx.cap().io, kCtx.cap().block, "/proc/self/maps", count_line)
            .expect("the bench reads its own mappings");
    // The path of a file can make a line longer than the reader gives.
    return count + lines.long_lines.raw();
}

// The page faults of the process that read no disk: the tenth word of
// /proc/self/stat.  The second word is the name of the program in parentheses.
// It can hold a blank and a parenthesis, so the count of the words starts after
// the last parenthesis.
[[nodiscard]] inline std::uint64_t read_faults() noexcept {
    ::fixy::FixedText<1024> const text = read_text<1024>("/proc/self/stat");
    ::fixy::TextView rest = text.view();
    while (true) {
        std::size_t const end = ::fixy::find(rest, ')').value_or(rest.size());
        if (end == rest.size()) break;
        rest = crucible::warden::detail::text_suffix(rest, end + 1);
    }
    for (int word = 2; word < 10; ++word) {
        std::size_t const space = ::fixy::find(rest, ' ').expect("the stat of a process has more than ten words");
        rest = crucible::warden::detail::text_suffix(rest, space + 1);
    }
    return bench::detail::leading_number(rest).expect("the tenth word of the stat of a process is a count");
}

struct Reading final {
    std::uint64_t resident = 0;
    std::uint64_t mapped = 0;
    std::uint64_t mappings = 0;
    std::uint64_t faults = 0;
};

[[nodiscard, gnu::noinline]] inline Reading read_process() noexcept {
    ::fixy::FixedText<4096> const status = read_text<4096>("/proc/self/status");
    return Reading{.resident = read_resident(),
                   .mapped = bytes_of_line(status.view(), "VmSize:"),
                   .mappings = count_mappings(),
                   .faults = read_faults()};
}

// The larger value of each field but the faults, which only grow.
[[nodiscard]] inline Reading most_of(Reading const& left, Reading const& right) noexcept {
    return Reading{.resident = ::fixy::max(left.resident, right.resident),
                   .mapped = ::fixy::max(left.mapped, right.mapped),
                   .mappings = ::fixy::max(left.mappings, right.mappings),
                   .faults = right.faults};
}

// ── Draws ──────────────────────────────────────────────────────────────

// The sizes of a mix.  The least size is a power of two.  The pattern mix has the
// sizes from 64 bytes to one byte less than 8 MiB.
struct MixedSizes final {
    std::size_t least = 64;
    std::uint32_t powers = 17;
    std::uint32_t padding = 0;
};

// The random words of a pattern.  The words of a key are the same in each run.
class Draws final {
public:
    explicit Draws(std::uint64_t key) noexcept : key_{key} {}

    [[nodiscard]] std::uint32_t next() noexcept {
        ::fixy::Index<4> const place = ::fixy::Index<4>::mask(static_cast<std::size_t>(position_));
        if (place.raw() == 0) words_ = ::foundation::core::Philox4x32::generate(position_ / 4, key_);
        ++position_;
        return words_.at(place);
    }

    // A size from the least one to one byte less than the least one times
    // 2^powers.  Each power of two in that range starts as many sizes as the others.
    [[nodiscard]] std::size_t next_size(MixedSizes sizes) noexcept {
        std::size_t const power = sizes.least << next() % sizes.powers;
        return power + next() % power;
    }

private:
    std::uint64_t key_ = 0;
    std::uint64_t position_ = 0;
    ::foundation::core::Philox4x32::Counter words_{};
};

// The blocks of the pattern mix in the slots of a Place, from slot 0 on.  Their sum
// stays within a share.  The Place takes, keeps, releases and gives the blocks.
class MixedBlocks final {
public:
    MixedBlocks(std::size_t share, std::uint64_t key, MixedSizes sizes = {}) noexcept
        : draws_{key}, sizes_{sizes}, share_{share} {}

    // Takes blocks until the share stands.  The last one is the rest of the share,
    // so the live bytes reach it.
    template <class Place>
    void fill(Place& place) noexcept {
        for (std::size_t bytes = next_size_(); live_ + bytes < share_; bytes = next_size_())
            keep_next_(place, bytes);
        keep_next_(place, share_ - live_);
    }

    // Keeps a block of the next size, after the give of drawn blocks until the share
    // has room for it.
    template <class Place>
    void turn_over(Place& place) noexcept {
        std::size_t const bytes = next_size_();
        while (live_ + bytes > share_ || count_ == kMostHeld) {
            std::size_t const drawn = draws_.next() % count_;
            auto block = place.release(drawn);
            --count_;
            if (drawn != count_) place.keep(drawn, place.release(count_));
            live_ -= block.size();
            place.give(std::move(block));
        }
        keep_next_(place, bytes);
    }

    template <class Place>
    void empty(Place& place) noexcept {
        while (count_ != 0) {
            --count_;
            place.give(place.release(count_));
        }
        live_ = 0;
    }

private:
    [[nodiscard]] std::size_t next_size_() noexcept { return draws_.next_size(sizes_); }

    template <class Place>
    void keep_next_(Place& place, std::size_t bytes) noexcept {
        place.keep(count_, place.take(bytes));
        ++count_;
        live_ += bytes;
    }

    Draws draws_;
    MixedSizes sizes_{};
    std::size_t share_ = 0;
    std::size_t count_ = 0;
    std::size_t live_ = 0;
};

// ── Threads in turns ───────────────────────────────────────────────────

// The memory of a cell of threads in turns, more than at the base, and its counts.
struct TurnCounts final {
    std::uint64_t peak = 0;
    std::uint64_t mapped_peak = 0;
    std::uint64_t live_peak = 0;
    // The resident memory after the last give of the first work, and after so many
    // seconds of small work.
    std::uint64_t held_0s = 0;
    std::uint64_t held_1s = 0;
    std::uint64_t held_5s = 0;
    std::uint64_t held_10s = 0;
    std::uint64_t faults = 0;
    std::uint64_t mappings = 0;
};

// Runs a cell of threads in turns (bench_alloc_cells_turns.cpp).
[[nodiscard]] TurnCounts run_in_turns(Cell const& cell) noexcept;

// Writes one word at each step of the first bytes of a block (bench_alloc_cells_programs.cpp).
void write_words(::foundation::UnwrittenBytes<kNatural> const& block, std::size_t bytes, std::size_t step) noexcept;
// Ends the program when write_words does not know the address of a block.
void check_address() noexcept;

// The values of the cell of a program of real size, and of one that writes a part of
// its blocks.
struct ProgramCounts final {
    // The bytes of the pages that some block of a program of real size used, and the
    // resident memory of the other one.
    std::uint64_t peak = 0;
    std::uint64_t mapped_peak = 0;
    std::uint64_t live_peak = 0;
    std::uint64_t mappings = 0;
    // The page faults, which only the other one gives.
    std::uint64_t faults = 0;
};

// Takes and gives the blocks of a program (bench_alloc_cells_programs.cpp).
[[nodiscard]] ProgramCounts run_program(Cell const& cell) noexcept;

// Takes, writes and gives the blocks of a program that writes a part of them
// (bench_alloc_cells_writers.cpp).
[[nodiscard]] ProgramCounts run_writer(Cell const& cell) noexcept;

}  // namespace alloc_cells
