// Bench of the reads of a ring of io_uring (fixy/concurrent/RingRequests.h) beside the plain read at an
// offset (read_full_at of fixy/os/Fs.h): a table that tells a caller when a ring is the right door.
//
// Cells
//   One batch reads some blocks, and it ends when each block is in memory.  A cell has three parts:
//     source   cache    the kernel holds each byte of the file in memory
//              device   the file is open with the direct flag, so each read goes to the disk
//     block    4 KiB, 64 KiB and 1 MiB
//     count    1, 8, 32 and 64 blocks in one batch
//
// Rows
//   Each cell has a row for each way to read the same blocks at the same offsets:
//     pread    one thread makes one call for each block
//     ring     one thread queues each block and makes one call for all of them
//     threads  eight threads divide the blocks, and each one makes one call for each of its blocks.  The
//              threads live for the whole row, each has a core, and they meet at a barrier before and
//              after each batch.  No queue stands between them, so this is the best case of a pool.  A
//              cell of one block has no such row
//   A sample is the time of one batch on the main thread.  The row pread runs for kRowNanos and at least
//   kLeastSamples batches, and the two other rows of its cell run the same count of batches.
//
// Values of a row
//   The p50, the p99 and the longest time of a batch, the bytes of a second, and the CPU time of the
//   process for one batch.  The CPU time counts each thread of the process, also the ones that the kernel
//   starts for a ring, and the spin of a thread that waits at the barrier.  The work of an interrupt can
//   count for no process.
//
// File
//   The file stands in a temporary folder of /var/tmp, because a ring gives a read of a file of tmpfs to a
//   thread of the kernel.  Each thread opens it, because a handle stays on its thread.  The offsets go
//   over the file in steps that no block divides, so no read continues the one before it.  A virtual disk
//   can answer from the memory of its host, and then a row of the device is faster than the disk.
//
// Counters
//   Each sample comes from a loop of this program, and the harness loads no program of the kernel for it.
//   Such a program runs at each system call.  It makes the row with the most calls slower, and a ring
//   would look better than it is.
//
// Cores
//   A core that the host reserves for benches enters the kernel more slowly: an empty call of the kernel
//   takes 684 ns there and 321 ns on the other cores of the same host.  So the rows with many calls are
//   slower on it.  From the cache, 64 blocks of 4 KiB take a ring 17 % less time than 64 calls there, and
//   the same time as them on the other cores.  Compare a row only with rows of the same cores.
//
// The 64 cells of a batch come from 64 scopes, one inside of the other.
//
// Command
//     python3 utils/bin/loop bench --cores 8 bench_ring_requests

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Barrier.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/RingRequests.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <fixy/os/Path.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/core/Array.h>
#include <foundation/core/Owner.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace io = ::fixy::io;

// A background context that reads a file, starts threads and waits for a ring.
using FileCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using cc::operator""_us;
using Policy = cc::SpinFor<10_us>;

constexpr std::size_t kPage = 4096;
constexpr std::size_t kMebibyte = std::size_t{1} << 20;
constexpr std::size_t kFileBytes = 256 * kMebibyte;
constexpr std::size_t kMostBlocks = 64;
constexpr std::uint32_t kThreads = 8;
// A step past some pages that no block divides, so the reads go over the file.
constexpr std::size_t kStepPages = 1237;
constexpr std::uint64_t kRowNanos = 500000000;
constexpr std::size_t kLeastSamples = 100;
constexpr std::size_t kMostSamples = 20000;
constexpr std::size_t kWarmup = 10;

// A buffer at the alignment that a read of a device needs.
using Bytes = ::fixy::HeapArray<std::byte, ::foundation::core::Alloc, kPage>;
using Buffers = ::fixy::FixedArray<Bytes, kMostBlocks>;
using File = fs::FileOf<fs::read_only>;
using Samples = ::fixy::FixedList<std::uint64_t, kMostSamples>;

enum class Source : std::uint8_t {
    cache,
    device,
};

// The way in which a row reads its blocks.
enum class Way : std::uint8_t {
    pread,
    ring,
    threads,
};

struct Cell final {
    Source source = Source::cache;
    std::size_t bytes = 0;
    std::size_t blocks = 0;
};

// The blocks of a batch that one thread reads.
struct Share final {
    std::size_t first = 0;
    std::size_t count = 0;
};

// The samples of a row, and the CPU time of the process for all of them.
struct Timed final {
    ::fixy::Box<Samples> samples = ::fixy::mint_box<Samples>(eff::testing::test().alloc);
    std::uint64_t cpu_ns = 0;
};

[[nodiscard]] std::uint64_t read_process_cpu_ns() noexcept {
    auto const clock =
        ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ProcessCpu>(::fixy::InitLoadCtx{eff::testing::init()});
    return clock.read(eff::testing::test().nondet)
        .match([](auto reading) noexcept { return reading.peek(); },
               [](::foundation::os::Errno) noexcept -> std::uint64_t {
                   ::fixy::fatal("the kernel gives the CPU time of a process");
               });
}

[[nodiscard]] Bytes zero_bytes(std::size_t count) noexcept {
    return ::fixy::mint_heap_array(
        eff::testing::bg().alloc,
        ::fixy::HeapCount<std::byte, kPage>::expect_fits(count, "a block of the bench fits a layout"), std::byte{0});
}

[[nodiscard]] ::fixy::Index<kMostBlocks> place_of(std::size_t block) noexcept {
    return ::fixy::Index<kMostBlocks>::check(block).expect("a batch has at most kMostBlocks blocks");
}

// The offset of a block of a batch, which each row of a cell reads.
[[nodiscard]] fs::FileOffset offset_of(Cell const& cell, std::size_t batch, std::size_t block) noexcept {
    std::size_t const pages = (kFileBytes - cell.bytes) / kPage + 1;
    std::size_t const page = (batch * cell.blocks + block) * kStepPages % pages;
    return fs::FileOffset{::fixy::narrow<std::int64_t>(page * kPage).expect("an offset of the file fits")};
}

// The folder of the file, which the end of the owner removes.
[[nodiscard]] fs::TemporaryDirectory make_folder() noexcept {
    fs::RootPlan plan{};
    plan.name_temporary_root(::fixy::absolute_path("/var/tmp"));
    ::fixy::TestRunnerCtx const test{eff::testing::test()};
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(test, plan);
    // A run that a signal stopped leaves its folder, and the sweep removes the folders of ended processes.
    static_cast<void>(fs::sweep_temporary_directories(test, roots.ref()).is_ok());
    return fs::mint_temporary_directory(test, roots.ref()).expect("the bench makes a folder in /var/tmp").consume();
}

// The folder of the file, with the rights of a caller.
template <::fixy::os::RightSet Rights>
[[nodiscard]] auto open_folder(FileCtx const& ctx, ::fixy::AbsolutePath const& folder) noexcept {
    fs::RootPlan plan{};
    auto const key = plan.add<Rights>(folder).expect("a plan holds the folder of the bench");
    ::foundation::os::RootSet const roots = fs::mint_root_set(::fixy::InitLoadCtx{eff::testing::init()}, plan);
    return fs::open_root<Rights>(ctx, roots.ref(), key).expect("the folder of the bench opens");
}

// Writes the file with the direct flag, so no byte of it waits for the disk later.  The bytes are not zero,
// because a virtual disk can keep a block of zeros without a write.
void write_file(FileCtx const& ctx, ::fixy::AbsolutePath const& folder) noexcept {
    auto const root = open_folder<::fixy::os::RightSet::lookup | ::fixy::os::RightSet::create>(ctx, folder);
    using WriteCreate = ::fixy::atom::fs::mode<fs::open_mode::WriteCreate>;
    auto const file =
        fs::mint_file_at<WriteCreate, ::fixy::atom::fs::with_flag<fs::flag::Direct>>(ctx, root.ref(), "blocks")
            .expect("the bench makes its file")
            .consume();
    Bytes const block = ::fixy::mint_heap_array_with(
        eff::testing::bg().alloc, ::fixy::HeapCount<std::byte, kPage>::constant<kMebibyte>(),
        [](std::size_t place) noexcept { return static_cast<std::byte>((place * 31 + place / 256 + 1) & 0xFFU); });
    for (std::size_t at = 0; at < kFileBytes; at += kMebibyte)
        if (fs::write_full(ctx, file.ref(), block.view()).is_err()) ::fixy::fatal("the bench writes its file");
}

// The file of a source, for the calling thread.
[[nodiscard]] File open_file(FileCtx const& ctx, ::fixy::AbsolutePath const& folder, Source source) noexcept {
    auto const root = open_folder<::fixy::os::RightSet::lookup>(ctx, folder);
    if (source == Source::cache)
        return fs::mint_file_at<fs::read_only>(ctx, root.ref(), "blocks").expect("the file opens").consume();
    return fs::mint_file_at<fs::read_only, ::fixy::atom::fs::with_flag<fs::flag::Direct>>(ctx, root.ref(), "blocks")
        .expect("the file opens with the direct flag")
        .consume();
}

// Reads the whole file one time, so the kernel holds each byte of it for the rows of the cache.
void fill_cache(FileCtx const& ctx, ::fixy::AbsolutePath const& folder) noexcept {
    File const file = open_file(ctx, folder, Source::cache);
    Bytes buffer = zero_bytes(kMebibyte);
    for (std::size_t at = 0; at < kFileBytes; at += kMebibyte) {
        fs::FileOffset const offset{::fixy::narrow<std::int64_t>(at).expect("an offset of the file fits")};
        auto [moved, back] = ::foundation::core::with_mut(std::move(buffer), [&ctx, &file, offset](auto run) noexcept {
            return fs::read_full_at(ctx, file.ref(), std::move(run), offset).value_or(0);
        });
        CRUCIBLE_FATAL_INVARIANT(moved == kMebibyte);
        buffer = std::move(back);
    }
}

[[nodiscard]] Buffers make_buffers(Cell const& cell, Share share) noexcept {
    Buffers buffers{};
    for (std::size_t block = share.first; block < share.first + share.count; ++block)
        buffers.set(place_of(block), zero_bytes(cell.bytes));
    return buffers;
}

// Reads the blocks of a share with one call for each.
void read_share(FileCtx const& ctx, File const& file, Cell const& cell, std::size_t batch, Share share,
                Buffers& buffers) noexcept {
    for (std::size_t block = share.first; block < share.first + share.count; ++block) {
        fs::FileOffset const offset = offset_of(cell, batch, block);
        auto [moved, back] = ::foundation::core::with_mut(
            buffers.exchange(place_of(block), Bytes{}), [&ctx, &file, offset](auto run) noexcept {
                return fs::read_full_at(ctx, file.ref(), std::move(run), offset).value_or(0);
            });
        CRUCIBLE_FATAL_INVARIANT(moved == cell.bytes);
        buffers.set(place_of(block), std::move(back));
    }
}

// Queues each of the first Left blocks, waits for all of them with one call, and puts the buffers back.
template <std::size_t Left, class Requests>
void read_queued(FileCtx const& ctx, File const& file, Requests& requests, Cell const& cell, std::size_t batch,
                 Buffers& buffers) noexcept {
    if constexpr (Left == 0) {
        requests.wait_for_each(ctx);
    } else {
        constexpr auto kPlace = ::foundation::core::index<Left - 1>();
        buffers.set(
            kPlace, cc::mint_completion<Policy, io::TransferEnd>([&ctx, &file, &requests, &cell, batch, &buffers,
                                                                  own = buffers.exchange(kPlace, Bytes{})](
                                                                     auto& /*cell*/, auto source) mutable noexcept {
                auto request =
                    requests.read(std::move(source), file.ref(), offset_of(cell, batch, Left - 1), std::move(own))
                        .expect("the ring has a free entry");
                read_queued<Left - 1>(ctx, file, requests, cell, batch, buffers);
                auto [end, back] = requests.wait(ctx, std::move(request));
                CRUCIBLE_FATAL_INVARIANT(end.is_ok());
                return std::move(back);
            }));
    }
}

// Reads one batch through the ring.
template <class Requests>
void read_batch(FileCtx const& ctx, File const& file, Requests& requests, Cell const& cell, std::size_t batch,
                Buffers& buffers) noexcept {
    switch (cell.blocks) {
        case 1:
            return read_queued<1>(ctx, file, requests, cell, batch, buffers);
        case 8:
            return read_queued<8>(ctx, file, requests, cell, batch, buffers);
        case 32:
            return read_queued<32>(ctx, file, requests, cell, batch, buffers);
        case kMostBlocks:
            return read_queued<kMostBlocks>(ctx, file, requests, cell, batch, buffers);
        default:
            break;
    }
    ::fixy::fatal("a cell of {} blocks has no batch of a ring", cell.blocks);
}

// Times run_batch(batch, state...), which gives the time of the batch, after a warmup.  It takes the count of
// samples, or it runs for kRowNanos and at least kLeastSamples when the count is none.  A linear object, such
// as the seat of a barrier, goes in as a state, because no closure can hold a reference to it.
template <class Batch, class... State>
[[nodiscard]] Timed time_batches(::fixy::Option<std::size_t> const& count, Batch const& run_batch,
                                 State&... state) noexcept {
    Timed timed{};
    for (std::size_t batch = 0; batch < kWarmup; ++batch)
        static_cast<void>(run_batch(batch, state...));
    std::uint64_t const cpu_before = read_process_cpu_ns();
    std::uint64_t const started = bench::detail::read_monotonic_ns();
    auto const has_enough = [&count, &timed, started]() noexcept {
        std::size_t const taken = timed.samples->size();
        return count.match([taken](std::size_t wanted) noexcept { return taken == wanted; },
                           [taken, started]() noexcept {
                               return taken == kMostSamples
                                   || (taken >= kLeastSamples
                                       && bench::detail::read_monotonic_ns() - started >= kRowNanos);
                           });
    };
    for (std::size_t batch = kWarmup; !has_enough(); ++batch)
        static_cast<void>(
            timed.samples->append(run_batch(batch, state...)).expect("a row has at most kMostSamples samples"));
    timed.cpu_ns = read_process_cpu_ns() - cpu_before;
    return timed;
}

// The time of a body in nanoseconds.
template <class Body>
[[nodiscard]] std::uint64_t time_once(Body const& body) noexcept {
    std::uint64_t const before = bench::detail::read_monotonic_ns();
    body();
    return bench::detail::read_monotonic_ns() - before;
}

[[nodiscard]] Timed time_pread(FileCtx const& ctx, ::fixy::AbsolutePath const& folder, Cell const& cell) noexcept {
    File const file = open_file(ctx, folder, cell.source);
    Share const share{.first = 0, .count = cell.blocks};
    Buffers buffers = make_buffers(cell, share);
    return time_batches(::fixy::none, [&](std::size_t batch) noexcept {
        return time_once([&]() noexcept { read_share(ctx, file, cell, batch, share, buffers); });
    });
}

template <class Requests>
[[nodiscard]] Timed time_ring(FileCtx const& ctx, ::fixy::AbsolutePath const& folder, Cell const& cell,
                              Requests& requests, std::size_t count) noexcept {
    File const file = open_file(ctx, folder, cell.source);
    Buffers buffers = make_buffers(cell, Share{.first = 0, .count = cell.blocks});
    return time_batches(::fixy::some(count), [&](std::size_t batch) noexcept {
        return time_once([&]() noexcept { read_batch(ctx, file, requests, cell, batch, buffers); });
    });
}

// The rows of eight threads.  The main thread is slot 0 of the barrier.
[[nodiscard]] Timed time_threads(FileCtx const& ctx, ::fixy::AbsolutePath const& folder, Cell const& cell,
                                 bench::Spread const& spread, std::size_t count) noexcept {
    std::size_t const each = cell.blocks / kThreads;
    ::fixy::FixedArray<std::uint32_t, 1> const group{kThreads};
    return cc::mint_central_barrier<Policy, kThreads>(
        group.view(), [&ctx, &folder, &cell, &spread, each, count](auto& /*barrier*/, auto seats) noexcept -> Timed {
            auto worker = [folder, cell, spread, each, count](::fixy::thread::BesideIndex, auto seat,
                                                              auto const& own_ctx) noexcept {
                bench::ThreadSlot const slot{seat.slot().raw()};
                bench::pin_calling_thread_to(spread.of_slot(slot).expect("a slot of the row"))
                    .expect("the pin of a thread to the CPU of its slot");
                FileCtx const file_ctx{eff::testing::bg()};
                File const file = open_file(file_ctx, folder, cell.source);
                Share const share{.first = slot.raw() * each, .count = each};
                Buffers buffers = make_buffers(cell, share);
                for (std::size_t batch = 0; batch < kWarmup + count; ++batch) {
                    seat.arrive_and_wait(own_ctx);
                    read_share(file_ctx, file, cell, batch, share, buffers);
                    seat.arrive_and_wait(own_ctx);
                }
                return std::move(seat).arrive_and_end(own_ctx);
            };
            decltype(seats) thread_seats{};
            while (seats.size() > 1) {
                static_cast<void>(thread_seats.append(seats.take_last().expect("the list holds a seat for each thread"))
                                      .expect("the threads have fewer seats than the row"));
            }
            auto main_slot = [&ctx, &folder, &cell, each, count,
                              seat = seats.take_last().expect("slot 0 has one seat")]() mutable noexcept -> Timed {
                File const file = open_file(ctx, folder, cell.source);
                Share const share{.first = 0, .count = each};
                Buffers buffers = make_buffers(cell, share);
                auto const read_beside_the_others = [&ctx, &file, &cell, share, &buffers](std::size_t batch,
                                                                                          auto& own_seat) noexcept {
                    own_seat.arrive_and_wait(ctx);
                    std::uint64_t const before = bench::detail::read_monotonic_ns();
                    read_share(ctx, file, cell, batch, share, buffers);
                    own_seat.arrive_and_wait(ctx);
                    return bench::detail::read_monotonic_ns() - before;
                };
                Timed timed = time_batches(::fixy::some(count), read_beside_the_others, seat);
                static_cast<void>(std::move(seat).arrive_and_end(ctx));
                return timed;
            };
            Timed timed = ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{},
                                                            std::move(thread_seats), worker, std::move(main_slot))
                              .match([](Timed value) noexcept { return value; },
                                     [](auto /*refusal*/) noexcept -> Timed {
                                         ::fixy::fatal("the bench starts the threads of the row");
                                     });
            std::move(seats).expect_empty("each seat of the row left the list");
            return timed;
        });
}

// The reports of the table: the 6 cells of one block have two rows, and the 18 other cells have three.
using Reports = ::fixy::FixedList<bench::Report, 66>;

[[nodiscard]] ::fixy::TextView name_of(Source source) noexcept {
    return source == Source::cache ? ::fixy::TextView{"cache"} : ::fixy::TextView{"device"};
}

[[nodiscard]] ::fixy::TextView name_of(Way way) noexcept {
    switch (way) {
        case Way::pread:
            return ::fixy::TextView{"pread"};
        case Way::ring:
            return ::fixy::TextView{"ring"};
        case Way::threads:
            return ::fixy::TextView{"8 threads"};
        default:
            break;
    }
    ::foundation::core::unreachable();
}

// Prints one row, and keeps its report for the JSON tail.
void keep_row(Reports& reports, Cell const& cell, Way way, Timed const& timed) {
    std::size_t const count = timed.samples->size();
    ::fixy::HeapArray<double> times = ::fixy::mint_heap_array_with<double>(
        eff::testing::test().alloc, ::fixy::HeapCount<double>::expect_fits(count, "the samples of a row fit"),
        [&timed](std::size_t index) noexcept {
            return static_cast<double>(*timed.samples->view().get(index).expect("the index is below the count"));
        });
    bench::Report report = bench::report_of_samples(bench::format_name("{} {} KiB x {} {}", name_of(cell.source),
                                                                       std::uint64_t{cell.bytes / 1024},
                                                                       std::uint64_t{cell.blocks}, name_of(way)),
                                                    ::fixy::ElementCount{1}, times);
    double const rows_bytes = static_cast<double>(cell.bytes * cell.blocks * count);
    bench::print("{}: p50={} p99={} max={} us, rate={} MiB/s, cpu={} us, batches={}\n", report.name.view(),
                 ::fixy::Fixed<2>{report.pct.p50 / 1000.0}, ::fixy::Fixed<2>{report.pct.p99 / 1000.0},
                 ::fixy::Fixed<2>{report.pct.max / 1000.0},
                 ::fixy::Fixed<0>{rows_bytes / static_cast<double>(kMebibyte) * 1e9 / report.wall_ns},
                 ::fixy::Fixed<2>{static_cast<double>(timed.cpu_ns) / static_cast<double>(count) / 1000.0},
                 std::uint64_t{count});
    bench::add_report(reports, std::move(report));
}

}  // namespace

int main() {
    bench::elevate_priority();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim)
        bench::print("  no claimed core: other work can use the CPUs of the threads, so each row is noisy\n");
    bench::pin_calling_thread_to(spread.of_slot(bench::kMeasuringSlot).expect("the slot of the main thread"))
        .expect("the pin of the main thread to slot 0");
    FileCtx const ctx{eff::testing::bg()};
    fs::TemporaryDirectory const owner = make_folder();
    ::fixy::AbsolutePath const folder =
        ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(owner.path().view()))
            .expect("the path of the folder is a path");
    write_file(ctx, folder);
    fill_cache(ctx, folder);

    using Engine = ::fixy::atom::io::engine<io::engine::IoUring>;
    using Entries = ::fixy::atom::io::sq_entries<kMostBlocks>;
    using SingleIssuer = ::fixy::atom::io::ring_flag<io::ring_flag::SingleIssuer>;
    using DeferTaskrun = ::fixy::atom::io::ring_flag<io::ring_flag::DeferTaskrun>;
    using Ring = io::RingOf<Engine, Entries, SingleIssuer, DeferTaskrun>;
    return io::mint_io_uring_ring<Engine, Entries, SingleIssuer, DeferTaskrun>(ctx).match(
        [&ctx, &folder, &spread](::fixy::Linear<Ring> made) noexcept {
            auto [_, ring] =
                cc::mint_ring_requests(ctx, std::move(made), [&ctx, &folder, &spread](auto& requests) noexcept {
                    Reports reports{};
                    for (Source const source : ::fixy::FixedArray<Source, 2>{Source::cache, Source::device}) {
                        for (std::size_t const bytes :
                             ::fixy::FixedArray<std::size_t, 3>{kPage, 16 * kPage, kMebibyte}) {
                            for (std::size_t const blocks :
                                 ::fixy::FixedArray<std::size_t, 4>{1u, 8u, 32u, kMostBlocks}) {
                                Cell const cell{.source = source, .bytes = bytes, .blocks = blocks};
                                Timed const pread = time_pread(ctx, folder, cell);
                                keep_row(reports, cell, Way::pread, pread);
                                std::size_t const count = pread.samples->size();
                                keep_row(reports, cell, Way::ring, time_ring(ctx, folder, cell, requests, count));
                                if (blocks >= kThreads)
                                    keep_row(reports, cell, Way::threads,
                                             time_threads(ctx, folder, cell, spread, count));
                            }
                        }
                    }
                    bench::emit_reports_json(reports.view(), bench::env_json());
                });
            static_cast<void>(std::move(ring).consume());
            return 0;
        },
        [](::foundation::os::Errno) noexcept {
            ::fixy::report(::fixy::Sink::Err, "bench_ring_requests: the kernel gives no ring of io_uring\n");
            return 1;
        });
}
