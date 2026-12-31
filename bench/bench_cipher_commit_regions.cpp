// Bench of the commit of many regions to a store on a disk (Cipher::commit_regions of crucible/Cipher.h)
// beside a store() and a record_event() of each region.
//
// Rows
//   Each count of regions, 1, 2, 8 and 64, has two rows with the same regions:
//     one by one   a store() and a record_event() of each region, one after the other
//     one call     one commit_regions() of all regions
//   A sample is the time until each region has its commit on the disk.  The two rows take their samples in
//   turns, so other work on the disk reaches both.  Each sample has a store of its own, which holds no object
//   and one commit, and the bench makes and removes that store outside of the time.
//
// Values of a row
//   The p50, the p99 and the longest time, and the CPU time of the process for one sample.  The CPU time
//   counts the threads that the kernel starts for the ring of the call.  Most of a sample is the wait for the
//   disk, so the row of the time tells about the disk and its load, and the CPU time tells about the code.
//
// Region
//   A region of 256 ops, whose image has 96 KB.
//
// Disk
//   The stores stand in a temporary folder of /var/tmp, because a sync of a file of tmpfs does nothing.
//
// Counters
//   The harness loads no program of the kernel for the samples, as in bench_ring_requests.  A reserved core
//   enters the kernel more slowly than another one (the cores of bench/bench_ring_requests.cpp), so compare
//   a row only with rows of the same cores.
//
// Command
//     python3 utils/bin/loop bench bench_cipher_commit_regions

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <crucible/Serialize.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Time.h>
#include <fixy/session/EventLog.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
using crucible::Cipher;
using Arena = ::fixy::BumpArena<crucible::DagArena>;
using StepId = ::fixy::session::StepId;

constexpr std::size_t kMostRegions = 64;
constexpr std::uint32_t kOps = 256;
constexpr std::size_t kSamples = 1000;
constexpr std::size_t kWarmup = 3;

// The samples of a row of count regions.  A row of many regions takes fewer, because each one takes longer.
[[nodiscard]] constexpr std::size_t samples_of(std::size_t count) noexcept {
    if (count <= 2) return kSamples;
    return count == kMostRegions ? kSamples / 10 : kSamples / 5;
}

using Samples = ::fixy::FixedList<std::uint64_t, kSamples>;
using Commits = ::fixy::FixedList<Cipher::RegionCommit, kMostRegions + 1>;

// The way in which a row commits its regions.
enum class Way : std::uint8_t {
    one_by_one,
    one_call,
};

// The samples of a row, and the CPU time of the process for all of them.
struct Timed final {
    Samples samples{};
    std::uint64_t cpu_ns = 0;
};

// The context of each store.  A context of the test source would time the faults of the tests of
// fixy/os/Fs.h too.
[[nodiscard]] ::fixy::BgLoadCtx store_ctx() noexcept { return ::fixy::BgLoadCtx{eff::testing::bg()}; }

[[nodiscard]] std::uint64_t read_process_cpu_ns() noexcept {
    auto const clock =
        ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ProcessCpu>(::fixy::InitLoadCtx{eff::testing::init()});
    return clock.read(eff::testing::test().nondet)
        .match([](auto reading) noexcept { return reading.peek(); },
               [](::foundation::os::Errno) noexcept -> std::uint64_t {
                   ::fixy::fatal("the kernel gives the CPU time of a process");
               });
}

// The region of a number: its number is a part of the hash of each op.
[[nodiscard]] crucible::DagRef<crucible::RegionNode> make_numbered_region(Arena& arena, std::uint64_t number) {
    return ::foundation::core::with_arena_frame(arena, [number](auto& frame) noexcept {
        constexpr auto alloc = eff::testing::bg().alloc;
        crucible::TensorMeta meta{};
        meta.set_shape(crucible::vector_tensor_shape(crucible::tensor_dim(64)));
        meta.dtype = crucible::ScalarType::Float;
        auto ops_run = crucible::make_op_run(alloc, frame, kOps);
        for (std::uint32_t place = 0; place < kOps; ++place) {
            crucible::TraceEntry& op = *ops_run.view().get(place).expect("the run holds each op");
            op.schema_hash = crucible::SchemaHash{(number << 32U) + place + 1};
            auto const holder = crucible::hold_op(ops_run, place);
            crucible::TraceEntry::set_inputs(frame, holder, frame.array(alloc, 1, meta),
                                             frame.array(alloc, 1, crucible::StorageSource{}),
                                             frame.array(alloc, 1, crucible::SlotId{}));
            crucible::TraceEntry::set_outputs(frame, holder, frame.array(alloc, 1, meta),
                                              frame.array(alloc, 1, crucible::StorageSource{}),
                                              frame.array(alloc, 1, crucible::SlotId{}));
        }
        return crucible::make_region(alloc, frame, ops_run).weaken();
    });
}

// The folder of the stores, which the end of the owner removes.
[[nodiscard]] fs::TemporaryDirectory make_folder() noexcept {
    fs::RootPlan plan{};
    plan.name_temporary_root(::fixy::absolute_path("/var/tmp"));
    ::fixy::TestRunnerCtx const test{eff::testing::test()};
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(test, plan);
    // A run that a signal stopped leaves its folder, and the sweep removes the folders of ended processes.
    static_cast<void>(fs::sweep_temporary_directories(test, roots.ref()).is_ok());
    return fs::mint_temporary_directory(test, roots.ref()).expect("the bench makes a folder in /var/tmp").consume();
}

// The new store "store" in the folder.
[[nodiscard]] Cipher make_store(fs::TemporaryDirectory const& folder) {
    ::foundation::os::PathText<Cipher::MAX_ROOT_PATH_BYTES> path{};
    path.append(folder.path().view()).expect("the path of the folder fits the path of a store");
    path.append(::fixy::TextView{"/store"}).expect("the name of the store fits its path");
    fs::RootPlan plan{};
    Cipher::RootKey const key = plan.add_made<fs::directory_rights>(
                                        ::fixy::sanitize_absolute_path(
                                            ::fixy::mint_tagged<::fixy::tags::source::External>(path.c_text().view()))
                                            .expect("the path of the store is absolute"))
                                    .expect("the plan holds the root of the store");
    ::foundation::os::RootSet const roots = fs::mint_root_set(::fixy::InitLoadCtx{eff::testing::init()}, plan);
    return Cipher::open(store_ctx(), store_ctx().cap().alloc, roots.ref(), key).expect("the bench opens its store");
}

// Commits the regions in the way of a row.  True when each one has its commit.
[[nodiscard]] bool commit_regions(Cipher& cipher, Way way, ::fixy::View<Cipher::RegionCommit const> commits) {
    auto const ctx = store_ctx();
    auto const view = cipher.mint_open_view(ctx);
    if (way == Way::one_call) return cipher.commit_regions(ctx, view, commits).is_ok();
    for (Cipher::RegionCommit const& commit : commits) {
        bool const is_committed = cipher.store(ctx, view, commit.payload)
                                      .match(
                                          [&](crucible::StoredObject object) {
                                              return cipher.record_event(ctx, view, object, commit.step_id).is_ok();
                                          },
                                          [](crucible::StoreError) { return false; });
        if (!is_committed) return false;
    }
    return true;
}

// Commits count regions to a new store in the way of a row, and adds the time to the row when is_timed.
void take_sample(fs::TemporaryDirectory const& folder, Way way, Commits const& commits, std::size_t count,
                 bool is_timed, Timed& row) {
    {
        Cipher cipher = make_store(folder);
        CRUCIBLE_BENCH_CHECK(
            commit_regions(cipher, Way::one_by_one, commits.view().window(0, 1).expect("the first commit")));
        auto const part = commits.view().window(1, count).expect("the list holds the regions of each row");
        std::uint64_t const cpu_before = read_process_cpu_ns();
        std::uint64_t const before = bench::detail::read_monotonic_ns();
        bool const is_committed = commit_regions(cipher, way, part);
        std::uint64_t const after = bench::detail::read_monotonic_ns();
        std::uint64_t const cpu_after = read_process_cpu_ns();
        CRUCIBLE_BENCH_CHECK(is_committed && cipher.last_committed_step() == ::fixy::some(StepId{count}));
        if (is_timed) {
            row.cpu_ns += cpu_after - cpu_before;
            static_cast<void>(row.samples.append(after - before).expect("a row has kSamples samples"));
        }
    }
    CRUCIBLE_BENCH_CHECK(
        fs::remove_tree_at(::fixy::TestRunnerCtx{eff::testing::test()}, folder.ref(), "store").is_ok());
}

using Reports = ::fixy::FixedList<bench::Report, 8>;

// Prints one row, and keeps its report for the JSON tail.
void keep_row(Reports& reports, std::size_t count, Way way, Timed const& timed) {
    ::fixy::HeapArray<double> times = ::fixy::mint_heap_array_with<double>(
        eff::testing::test().alloc,
        ::fixy::HeapCount<double>::expect_fits(timed.samples.size(), "the samples of a row fit"),
        [&timed](std::size_t index) noexcept {
            return static_cast<double>(*timed.samples.get(index).expect("the index is below the count"));
        });
    ::fixy::TextView const name = way == Way::one_call ? ::fixy::TextView{"one call"} : ::fixy::TextView{"one by one"};
    bench::Report report = bench::report_of_samples(bench::format_name("{} regions, {}", std::uint64_t{count}, name),
                                                    ::fixy::ElementCount{1}, times);
    bench::print("{}: p50={} p99={} max={} ms, cpu={} ms, samples={}\n", report.name.view(),
                 ::fixy::Fixed<2>{report.pct.p50 / 1e6}, ::fixy::Fixed<2>{report.pct.p99 / 1e6},
                 ::fixy::Fixed<2>{report.pct.max / 1e6},
                 ::fixy::Fixed<3>{static_cast<double>(timed.cpu_ns) / static_cast<double>(timed.samples.size()) / 1e6},
                 std::uint64_t{timed.samples.size()});
    bench::add_report(reports, std::move(report));
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    Arena arena = ::fixy::mint_bump_arena<crucible::DagArena>(
        ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 20});
    Commits commits{};
    for (std::uint64_t number = 0; number <= kMostRegions; ++number) {
        static_cast<void>(commits
                              .append(Cipher::RegionCommit{
                                  .payload = Cipher::content_addressed(make_numbered_region(arena, number + 1)),
                                  .step_id = StepId{number}})
                              .expect("the list holds the regions of each row"));
    }
    fs::TemporaryDirectory const folder = make_folder();
    Reports reports{};
    for (std::size_t const count : ::fixy::FixedArray<std::size_t, 4>{1u, 2u, 8u, kMostRegions}) {
        Timed one_by_one{};
        Timed one_call{};
        for (std::size_t sample = 0; sample < kWarmup + samples_of(count); ++sample) {
            bool const is_timed = sample >= kWarmup;
            take_sample(folder, Way::one_by_one, commits, count, is_timed, one_by_one);
            take_sample(folder, Way::one_call, commits, count, is_timed, one_call);
        }
        keep_row(reports, count, Way::one_by_one, one_by_one);
        keep_row(reports, count, Way::one_call, one_call);
    }
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
