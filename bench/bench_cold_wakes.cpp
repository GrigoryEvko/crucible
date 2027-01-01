// The first takes of a thread that slept for a long time.
//
//   bench_cold_wakes            one run of about a minute, on the CPUs of the process
//   bench_cold_wakes --short    the same steps with few threads and short rests, for a test of the program
//
// Work
//   512 threads each hold 8 MiB in blocks of 1 KiB.  A thread frees each block but one of 64, in a scattered
//   order, and sleeps for 16 s.  When it wakes, it empties its bins and takes 4,000 blocks, with one write into
//   each.  The run keeps the time of the first 40, of the first 400 and of all 4,000 takes.  Then the thread
//   frees them, fills its blocks again and sleeps again.
//   The memory helper of the process runs beside the threads, as in a program that turns it on.
//
// Wakes
//   The first rest of the thread k lasts k parts of 512 of a whole rest, and no row holds that wake.  So the later
//   wakes come one after the other, 31 ms apart, and they meet each point of a period of the helper.  The rows
//   have two wakes of each thread.
//   In 16 s, the other threads push the code and the records of a thread out of the caches.  So a row shows the
//   lines that a take reads, and not the speed of a loop of takes.
//
// Cores
//   Each thread has one CPU of the affinity of the process, and the last CPU belongs to the first thread and to the
//   helper.  A claim of eight reserved cores of one L3 group gives seven CPUs to the threads.
//
// Frames
//   The time of many takes depends on the frames of the host.  When the free memory of the host is in single pages,
//   the page tables of a block span more lines, and 4,000 takes need up to two times as long.  So a run first takes
//   12,000 MiB in huge pages and gives them back.  The next maps then find whole blocks of frames.  The output
//   has the share that the host gave as huge pages.  A run with a low share measures the host and not the
//   allocator, so the command that reads the output drops it (utils/assay/loop/cold_wakes.py).
//
// Output
//   One line of JSON with integers:
//     {"suite": "cold-wakes", "threads": 512, "huge_frames_percent": 100, "rows": [
//      {"name": "first-40-takes", "samples": 1024, "p50_ns": 14210, "p99_ns": 29900}, ...]}
//   The program measures with the clock of the process, whose read waits for the loads before it.

#include <crucible/warden/CpuTopology.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Args.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_alloc_cells_process.h"
#include "bench_harness.h"

namespace cold_wakes {

namespace {

namespace alloc = ::foundation::alloc;
namespace eff = ::foundation::effects;
namespace os = ::foundation::os;
using alloc_cells::kCtx;
using ::foundation::core::ByteCount;
using ::foundation::heap::RawHeap;

constexpr ::fixy::BgLoadCtx kStarter{eff::testing::bg()};

constexpr std::size_t kMostThreads = 512;
constexpr std::size_t kCountedWakes = 2;
constexpr std::uint64_t kMillisecond = 1000000;
constexpr std::uint64_t kLongestRest = 16000 * kMillisecond;
constexpr std::size_t kMebibyte = std::size_t{1} << 20;

// The blocks of a thread, of which one in kLiveOf stays.  The step of a walk is a prime, so a walk meets each block one
// time, in an order that no slab has.
constexpr std::size_t kBlockBytes = 1024;
constexpr std::size_t kBlocks = 8192;
constexpr std::size_t kLiveOf = 64;
constexpr std::size_t kWalkStep = 1597;

// The counts of the takes after a wake, each with a row.
constexpr std::size_t kRows = 3;
constexpr ::fixy::FixedArray<std::size_t, kRows> kTakes{40, 400, 4000};
constexpr ::fixy::FixedArray<::fixy::TextView, kRows> kNames{
    ::fixy::TextView{"first-40-takes"}, ::fixy::TextView{"first-400-takes"}, ::fixy::TextView{"first-4000-takes"}};

// The size of a run.
struct Plan final {
    std::size_t threads = kMostThreads;
    std::uint64_t rest_nanoseconds = kLongestRest;
    std::size_t fresh_bytes = 12000 * kMebibyte;
};
constexpr Plan kShortPlan{.threads = 8, .rest_nanoseconds = 20 * kMillisecond, .fresh_bytes = 64 * kMebibyte};

// The times of all wakes, one row after the other.  Each thread writes the places of its own wakes one time.
class Times final {
public:
    void keep(::fixy::Index<kRows> row, std::size_t sample, std::uint64_t nanoseconds) noexcept {
        cells_.with_element(place_of_(row, sample), [nanoseconds](::fixy::Atomic<std::uint64_t>& cell) noexcept {
            cell.store_release(nanoseconds);
        });
    }
    [[nodiscard]] std::uint64_t nanoseconds_of(::fixy::Index<kRows> row, std::size_t sample) const noexcept {
        return cells_.at(place_of_(row, sample)).load_acquire();
    }

private:
    static constexpr std::size_t kSamples = kMostThreads * kCountedWakes;
    using Place = ::fixy::Index<kRows * kSamples>;

    [[nodiscard]] static Place place_of_(::fixy::Index<kRows> row, std::size_t sample) noexcept {
        return Place::check(::fixy::strict_add(::fixy::strict_mul(row.raw(), kSamples), sample))
            .expect("each counted wake has a place");
    }

    ::fixy::FixedArray<::fixy::Atomic<std::uint64_t>, kRows * kSamples> cells_{};
};

[[nodiscard]] alloc::SizeClass class_of_blocks() noexcept {
    return alloc::class_of_rounded_bytes(ByteCount{kBlockBytes}).expect("a block of 1 KiB has a class");
}

void rest_for(std::uint64_t nanoseconds) noexcept {
    ::fixy::time::mint_bounded_sleep<kLongestRest>(kStarter)
        .sleep_for(nanoseconds)
        .expect("a thread of the bench can sleep");
}

// The blocks of one thread, on its heap.
class SleeperBlocks final {
public:
    SleeperBlocks() noexcept : heap_{alloc::claim_thread_heap(kCtx.cap().alloc)} {}
    SleeperBlocks(SleeperBlocks const&) = delete("the blocks belong to the heap of one thread");
    SleeperBlocks& operator=(SleeperBlocks const&) = delete("the blocks belong to the heap of one thread");
    ~SleeperBlocks() {
        for (std::size_t index = 0; index < kBlocks; ++index)
            release_(index);
    }

    // Takes each block that is absent.
    void fill() noexcept {
        for (std::size_t index = 0; index < kBlocks; ++index)
            if (held_.at(::fixy::Index<kBlocks>::mask(index)) == alloc::AddressWord{}) take_(index);
    }

    void free_most() noexcept {
        for (std::size_t step = 0; step < kBlocks; ++step) {
            std::size_t const index = step * kWalkStep % kBlocks;
            if (index % kLiveOf != 0) release_(index);
        }
    }

    // Empties the bins, and then takes the blocks of each row, with the time from the first take on.  A thread calls this
    // one time in a rest, so the compiler would take it for cold code, with no alignment.  The time of the same takes
    // would then change with the code in front of it.
    [[nodiscard, gnu::hot, gnu::noinline, gnu::aligned(64)]] ::fixy::FixedArray<std::uint64_t, kRows>
    take_after_rest() noexcept {
        heap_.flush_bins();
        ::fixy::FixedArray<std::uint64_t, kRows> times{};
        std::size_t index = 0;
        std::size_t taken = 0;
        os::MonotonicStamp const start = os::monotonic_nanoseconds();
        for (::fixy::Index<kRows> const row : times.indices()) {
            for (; taken < kTakes.at(row); ++index) {
                if (index % kLiveOf == 0) continue;
                take_(index);
                ++taken;
            }
            times.set(row, os::nanoseconds_since(os::monotonic_nanoseconds(), start)
                               .expect("the clock of the process never goes back")
                               .raw());
        }
        return times;
    }

private:
    void take_(std::size_t index) noexcept {
        alloc::AddressWord const block = RawHeap::allocate(eff::testing::test(), heap_, size_class_);
        RawHeap::write_first_word(eff::testing::test(), block, index);
        held_.set(::fixy::Index<kBlocks>::mask(index), block);
    }

    // The word of a block names it, so a block that lost its bytes ends the bench.
    void release_(std::size_t index) noexcept {
        ::fixy::Index<kBlocks> const place = ::fixy::Index<kBlocks>::mask(index);
        alloc::AddressWord const block = held_.at(place);
        if (block == alloc::AddressWord{}) return;
        if (RawHeap::read_first_word(eff::testing::test(), block) != index)
            ::fixy::fatal("the block {} of a thread lost its word", index);
        RawHeap::release(eff::testing::test(), heap_, size_class_, block);
        held_.set(place, alloc::AddressWord{});
    }

    alloc::HeapState& heap_;
    alloc::SizeClass const size_class_ = class_of_blocks();
    ::fixy::FixedArray<alloc::AddressWord, kBlocks> held_{};
};

void run_sleeper(Times& times, Plan const& plan, std::size_t thread) noexcept {
    SleeperBlocks blocks{};
    blocks.fill();
    for (std::size_t wake = 0; wake <= kCountedWakes; ++wake) {
        blocks.free_most();
        rest_for(wake == 0 ? plan.rest_nanoseconds / plan.threads * thread : plan.rest_nanoseconds);
        ::fixy::FixedArray<std::uint64_t, kRows> const taken = blocks.take_after_rest();
        if (wake != 0) {
            for (::fixy::Index<kRows> const row : taken.indices())
                times.keep(row, thread * kCountedWakes + wake - 1, taken.at(row));
        }
        blocks.fill();
    }
}

// Takes the bytes in huge pages and gives them back (the frames).  Gives the share that came in huge pages, in percent.
[[nodiscard]] std::uint64_t make_fresh_frames(std::size_t bytes) noexcept {
    os::Reservation reservation = os::reserve(ByteCount{bytes}, os::ReserveAlignment::huge_page)
                                      .expect("the host gives the addresses of the fresh frames");
    bench::do_not_optimize(reservation.advise_huge(reservation.whole()));
    os::CommittedRange const committed =
        reservation.commit(reservation.whole()).expect("the host commits the fresh frames");
    static_cast<void>(reservation.populate(committed).expect("the host gives the fresh frames"));
    ::fixy::FixedText<2048> const text = alloc_cells::read_text<2048>("/proc/self/smaps_rollup");
    return alloc_cells::bytes_of_line(text.view(), "AnonHugePages:") * 100 / bytes;
}

// Takes as many blocks as a take needs to start the memory helper, on the CPU of the calling thread.
void start_memory_helper() noexcept {
    ::fixy::pages::set_memory_helper(kStarter, ::fixy::pages::MemoryHelper::on);
    SleeperBlocks first{};
    first.fill();
    SleeperBlocks second{};
    second.fill();
}

// The percentiles of the first count times of a row.
[[nodiscard]] bench::Percentiles percentiles_of(Times const& times, ::fixy::Index<kRows> row,
                                                std::size_t count) noexcept {
    ::fixy::HeapArray<double> samples = ::fixy::mint_heap_array_with(
        kCtx.cap().alloc, ::fixy::HeapCount<double>::expect_fits(count, "the samples of a row fit a layout"),
        [&times, row](std::size_t sample) noexcept { return static_cast<double>(times.nanoseconds_of(row, sample)); });
    return bench::Percentiles::compute(samples);
}

void print_rows(Times const& times, Plan const& plan, std::uint64_t huge_percent) noexcept {
    std::size_t const count = plan.threads * kCountedWakes;
    bench::print("{{\"suite\": \"cold-wakes\", \"threads\": {}, \"huge_frames_percent\": {}, \"rows\": [", plan.threads,
                 huge_percent);
    for (::fixy::Index<kRows> const row : kTakes.indices()) {
        bench::Percentiles const found = percentiles_of(times, row, count);
        bench::print("{}{{\"name\": \"{}\", \"samples\": {}, \"p50_ns\": {}, \"p99_ns\": {}}}",
                     row.raw() == 0 ? ::fixy::TextView{""} : ::fixy::TextView{", "}, kNames.at(row), count,
                     ::fixy::saturating_narrow<std::uint64_t>(found.p50),
                     ::fixy::saturating_narrow<std::uint64_t>(found.p99));
    }
    bench::print("]}}\n");
}

// The CPUs of the process without the last one, which the calling thread takes.
[[nodiscard]] ::fixy::AffinityMask take_last_cpu() noexcept {
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    ::fixy::AffinityMask const allowed = bench::cpus_of_bench_host(crucible::warden::allowed_cpus(startup));
    if (allowed.popcount() < 2) ::fixy::fatal("the bench needs two CPUs, and the process has {}", allowed.popcount());
    ::fixy::AffinityMask others{};
    ::fixy::Option<::fixy::CpuIndex> last = ::fixy::none;
    for (::fixy::CpuIndex const cpu : allowed) {
        for (::fixy::CpuIndex const before : last)
            others = ::fixy::AffinityLattice::join(
                others, ::foundation::algebra::lattices::mask_of_cpu(before).expect("a CPU of a mask has a mask"));
        last = ::fixy::some(cpu);
    }
    bench::pin_calling_thread_to(std::move(last).expect("the process has a CPU"))
        .expect("the first thread takes the last CPU of the process");
    return others;
}

void run(Plan const& plan) noexcept {
    std::uint64_t const huge_percent = make_fresh_frames(plan.fresh_bytes);
    ::fixy::AffinityMask const cpus = take_last_cpu();
    start_memory_helper();
    static constinit Times times{};
    using Count = ::fixy::thread::BesideCount<kMostThreads>;
    ::fixy::thread::run_beside_each(
        kStarter,
        ::fixy::thread::ThreadOptions{.affinity = cpus, .placement = ::fixy::thread::ThreadPlacement::OneCpuEach},
        Count::check(plan.threads).expect("a plan has at most the threads of the bench"),
        [plan](::fixy::thread::BesideIndex thread) noexcept { run_sleeper(times, plan, thread.raw()); },
        []() noexcept {})
        .expect("the host starts the threads of the bench");
    print_rows(times, plan, huge_percent);
}

}  // namespace

}  // namespace cold_wakes

int main() {
    ::fixy::os::Args const words = ::fixy::os::args();
    bool const is_short = words.size() == 2 && words.get(1).is_some_and([](::fixy::CText word) noexcept {
        return word.view() == "--short";
    });
    if (words.size() > 1 && !is_short) {
        ::fixy::report(::fixy::Sink::Err, "usage: bench_cold_wakes [--short]\n");
        return 2;
    }
    cold_wakes::run(is_short ? cold_wakes::kShortPlan : cold_wakes::Plan{});
    return 0;
}
