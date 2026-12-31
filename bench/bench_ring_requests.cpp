// Microbench of the reads of a ring of io_uring (fixy/concurrent/RingRequests.h) beside the plain
// read at an offset (read_full_at of fixy/os/Fs.h), on one thread.
//
// Each pair reads the same bytes into the same buffers:
//   one read of 4 KiB          the pair in which a ring costs the most beside its work
//   one read of 1 MiB          the pair in which the copy of the bytes takes most of the time
//   64 reads of 4 KiB          64 calls of the kernel beside one
//
// The file has no name, and it stands in /var/tmp, because a ring gives a read of a file of tmpfs to
// a thread of the kernel.  The kernel holds each byte of it in memory, so no row reads a device, and
// the rows follow the code and not the disk.
//
// The 64 cells come from 64 scopes, one inside of the other.

#include <fixy/Core.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/RingRequests.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <fixy/os/Path.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace io = ::fixy::io;
using c::operator""_us;

// A background context that reads a file and waits for a ring.
using FileCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using Bytes = ::fixy::HeapArray<std::byte>;
using Policy = c::SpinFor<0_us>;

constexpr std::size_t kRowWallMs = 2000;
constexpr std::uint32_t kPage = 4096;
constexpr std::uint32_t kMebibyte = std::uint32_t{1} << 20;
constexpr std::size_t kFlight = 64;
constexpr std::int64_t kFileBytes = std::int64_t{64} * kMebibyte;
// A step past some pages that no row divides, so the rows walk over the file.
constexpr std::int64_t kStepPages = 1237;

// The offset of the next read of a count of bytes.
class Walk final {
    std::int64_t page_ = 0;

public:
    [[nodiscard]] fs::FileOffset next(std::int64_t bytes) noexcept {
        page_ = (page_ + kStepPages) % ((kFileBytes - bytes) / kPage + 1);
        return fs::FileOffset{page_ * kPage};
    }
};

template <std::uint32_t Count>
[[nodiscard]] Bytes zero_bytes() noexcept {
    return ::fixy::mint_heap_array(eff::testing::bg().alloc, ::fixy::HeapCount<std::byte>::constant<Count>(),
                                   std::byte{0});
}

[[nodiscard]] fs::TemporaryFile make_file(FileCtx const& ctx) noexcept {
    fs::RootPlan plan{};
    auto const key = plan.add<::fixy::os::RightSet::create>(::fixy::absolute_path("/var/tmp"))
                         .expect("a plan holds the root of the bench");
    ::foundation::os::RootSet const roots = fs::mint_root_set(::fixy::InitLoadCtx{eff::testing::init()}, plan);
    auto const folder = fs::open_root<::fixy::os::RightSet::create>(ctx, roots.ref(), key).expect("/var/tmp opens");
    fs::TemporaryFile file = fs::mint_temporary_file_at(ctx, folder.ref()).expect("a file of /var/tmp").consume();
    Bytes const block = zero_bytes<kMebibyte>();
    for (std::int64_t at = 0; at < kFileBytes; at += kMebibyte)
        if (fs::write_full(ctx, file.ref(), block.view()).is_err()) ::fixy::fatal("the bench writes its file");
    return file;
}

// The row of a body with the pin and the wall cap of each row.
template <class Body>
[[nodiscard]] bench::Report measure_row(::fixy::TextView name, Body&& body) {
    bench::Run run{name};
    for (::fixy::CpuIndex const core : bench::env_core())
        static_cast<void>(run.core(core));
    static_cast<void>(run.max_wall_ms(kRowWallMs));
    return run.measure(static_cast<Body&&>(body));
}

[[nodiscard]] std::uint64_t round_to_integer(double value) noexcept {
    return ::fixy::saturating_narrow<std::uint64_t>(value + 0.5);
}

// The two rows of one pair, and the ratio of their medians.
void print_pair(::fixy::TextView name, bench::Report const& plain, bench::Report const& ring) noexcept {
    double const base = plain.pct.p50 > 0.0 ? plain.pct.p50 : 1.0;
    bench::print("{}: plain p50={} p99={} max={} ns, ring p50={} p99={} max={} ns, ratio={} permille\n", name,
                 round_to_integer(plain.pct.p50), round_to_integer(plain.pct.p99), round_to_integer(plain.pct.max),
                 round_to_integer(ring.pct.p50), round_to_integer(ring.pct.p99), round_to_integer(ring.pct.max),
                 round_to_integer(ring.pct.p50 * 1000.0 / base));
}

void expect_moved(io::TransferEnd const& end, std::size_t count) noexcept {
    CRUCIBLE_FATAL_INVARIANT(end.match([count](::fixy::ByteCount moved) noexcept { return moved.raw() == count; },
                                       [](io::ShortTransfer const&) noexcept { return false; }));
}

// The row of one plain read of the bytes of a buffer.
template <std::uint32_t Count>
[[nodiscard]] bench::Report measure_plain(::fixy::TextView name, FileCtx const& ctx, fs::TemporaryFile const& file) {
    Bytes buffer = zero_bytes<Count>();
    Walk walk{};
    return measure_row(name, [&] {
        fs::FileOffset const offset = walk.next(Count);
        auto [moved, back] = ::foundation::core::with_mut(std::move(buffer), [&ctx, &file, offset](auto run) noexcept {
            return fs::read_full_at(ctx, file.ref(), std::move(run), offset).value_or(0);
        });
        CRUCIBLE_FATAL_INVARIANT(moved == Count);
        buffer = std::move(back);
    });
}

// The row of one read of a ring that waits for it at once.
template <std::uint32_t Count, class Requests>
[[nodiscard]] bench::Report measure_ring(::fixy::TextView name, FileCtx const& ctx, fs::TemporaryFile const& file,
                                         Requests& requests) {
    Bytes buffer = zero_bytes<Count>();
    Walk walk{};
    return measure_row(name, [&] {
        fs::FileOffset const offset = walk.next(Count);
        buffer = c::mint_completion<Policy, io::TransferEnd>(
            [&ctx, &file, &requests, offset, own = std::move(buffer)](auto& /*cell*/, auto source) mutable noexcept {
                auto request = requests.read(std::move(source), file.ref(), offset, std::move(own))
                                   .expect("the ring has a free entry");
                auto [end, back] = requests.wait(ctx, std::move(request));
                expect_moved(end, Count);
                return std::move(back);
            });
    });
}

using Buffers = ::fixy::FixedArray<Bytes, kFlight>;

// Queues a read into each of the first Left buffers, waits for all of them with one call, and puts
// the buffers back.
template <std::size_t Left, class Requests>
void read_each(FileCtx const& ctx, fs::TemporaryFile const& file, Requests& requests, Walk& walk,
               Buffers& buffers) noexcept {
    if constexpr (Left == 0) {
        requests.wait_for_each(ctx);
    } else {
        constexpr auto kPlace = ::foundation::core::index<Left - 1>();
        buffers.set(kPlace, c::mint_completion<Policy, io::TransferEnd>(
                                [&ctx, &file, &requests, &walk, &buffers, own = buffers.exchange(kPlace, Bytes{})](
                                    auto& /*cell*/, auto source) mutable noexcept {
                                    auto request =
                                        requests.read(std::move(source), file.ref(), walk.next(kPage), std::move(own))
                                            .expect("the ring has a free entry");
                                    read_each<Left - 1>(ctx, file, requests, walk, buffers);
                                    auto [end, back] = requests.wait(ctx, std::move(request));
                                    expect_moved(end, kPage);
                                    return std::move(back);
                                }));
    }
}

template <class Requests>
[[nodiscard]] bench::Report measure_ring_flight(::fixy::TextView name, FileCtx const& ctx,
                                                fs::TemporaryFile const& file, Requests& requests) {
    Buffers buffers{};
    for (std::size_t place = 0; place < kFlight; ++place)
        buffers.set(::fixy::Index<kFlight>::check(place).expect("the loop stays below the count"), zero_bytes<kPage>());
    Walk walk{};
    return measure_row(name, [&] { read_each<kFlight>(ctx, file, requests, walk, buffers); });
}

[[nodiscard]] bench::Report measure_plain_flight(::fixy::TextView name, FileCtx const& ctx,
                                                 fs::TemporaryFile const& file) {
    // The buffers of the 64 reads stand one after the other in one array.
    Bytes buffer = zero_bytes<kPage * kFlight>();
    Walk walk{};
    return measure_row(name, [&] {
        auto [moved, back] = ::foundation::core::with_mut(std::move(buffer), [&ctx, &file, &walk](auto run) noexcept {
            std::size_t count = 0;
            static_cast<void>(::foundation::core::for_each_chunk<kPage>(std::move(run), [&](auto own) noexcept {
                count += fs::read_full_at(ctx, file.ref(), std::move(own), walk.next(kPage)).value_or(0);
            }));
            return count;
        });
        CRUCIBLE_FATAL_INVARIANT(moved == kPage * kFlight);
        buffer = std::move(back);
    });
}

}  // namespace

int main() {
    bench::elevate_priority();
    FileCtx const ctx{eff::testing::bg()};
    fs::TemporaryFile const file = make_file(ctx);

    using Engine = ::fixy::atom::io::engine<io::engine::IoUring>;
    using Entries = ::fixy::atom::io::sq_entries<kFlight>;
    using SingleIssuer = ::fixy::atom::io::ring_flag<io::ring_flag::SingleIssuer>;
    using DeferTaskrun = ::fixy::atom::io::ring_flag<io::ring_flag::DeferTaskrun>;
    using Ring = io::RingOf<Engine, Entries, SingleIssuer, DeferTaskrun>;
    return io::mint_io_uring_ring<Engine, Entries, SingleIssuer, DeferTaskrun>(ctx).match(
        [&ctx, &file](::fixy::Linear<Ring> made) noexcept {
            auto [_, ring] = c::mint_ring_requests(ctx, std::move(made), [&ctx, &file](auto& requests) noexcept {
                bench::Report plain_page = measure_plain<kPage>("plain read of 4 KiB", ctx, file);
                bench::Report ring_page = measure_ring<kPage>("ring read of 4 KiB", ctx, file, requests);
                bench::Report plain_large = measure_plain<kMebibyte>("plain read of 1 MiB", ctx, file);
                bench::Report ring_large = measure_ring<kMebibyte>("ring read of 1 MiB", ctx, file, requests);
                bench::Report plain_flight = measure_plain_flight("plain 64 reads of 4 KiB", ctx, file);
                bench::Report ring_flight = measure_ring_flight("ring 64 reads of 4 KiB", ctx, file, requests);
                print_pair("one read of 4 KiB", plain_page, ring_page);
                print_pair("one read of 1 MiB", plain_large, ring_large);
                print_pair("64 reads of 4 KiB", plain_flight, ring_flight);
                ::fixy::FixedArray<bench::Report, 6> const reports{std::move(plain_page),   std::move(ring_page),
                                                                   std::move(plain_large),  std::move(ring_large),
                                                                   std::move(plain_flight), std::move(ring_flight)};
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
