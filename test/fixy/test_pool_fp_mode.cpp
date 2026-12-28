// Tests of the floating-point mode of the work of a pool (the mode of a job of
// fixy/concurrent/WorkerPool.h).
//
// A job reads the mode of its thread from the results of two products and two
// sums.  Each check runs on two hosts: the seats of one started in the mode of
// the base, and the seats of the other one started under a flush of subnormal
// values.
//
//   Joins and grains  a half and a grain that another member runs have the
//                     mode of the thread that gave them away, also in a run that a
//                     job starts inside a scope of its own
//   Foreign writes    a run has the mode that foreign code set before it
//   Started threads   a thread starts in the mode of its starter
//   After a call      the caller has its mode back

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/FpMode.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/FpControl.h>

#include "../bounded_wait.h"
#include "foreign_fp_write.h"
#include "pool_host_rig.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;
namespace core = ::foundation::core;
namespace os = ::foundation::os;
namespace eff = ::foundation::effects;

using ::bounded_wait::wait_for;
using Host = ::pool_host_rig::Host;
using Worker = cc::PoolWorker<::pool_host_rig::kSeats, ::pool_host_rig::kSlots>;
using RunCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr core::FpMode kUpward{.rounding = core::RoundingMode::RP};

// The products and the sums run in functions that GCC does not see into, so
// each one runs in the mode of the thread at its call.
[[gnu::noipa]] float multiply(float left, float right) noexcept { return left * right; }
[[gnu::noipa]] float add(float left, float right) noexcept { return left + right; }

[[nodiscard]] std::uint32_t bits_of(float value) noexcept { return ::fixy::bit_cast<std::uint32_t>(value); }

// The mode of the calling thread as four bits: a subnormal result stays, a
// subnormal input stays, a sum rounds up, and a sum rounds down.
constexpr std::uint32_t kKeepsResult = 1;
constexpr std::uint32_t kKeepsInput = 2;
constexpr std::uint32_t kRoundsUp = 4;
constexpr std::uint32_t kRoundsDown = 8;
[[nodiscard]] std::uint32_t read_mode() noexcept {
    std::uint32_t mode = 0;
    if (bits_of(multiply(0x1p-100F, 0x1p-40F)) != 0) mode |= kKeepsResult;
    if (bits_of(multiply(0x1p-140F, 0x1p20F)) != 0) mode |= kKeepsInput;
    if (bits_of(add(1.0F, 0x1p-24F)) != bits_of(1.0F)) mode |= kRoundsUp;
    if (bits_of(add(-1.0F, -0x1p-24F)) != bits_of(-1.0F)) mode |= kRoundsDown;
    return mode;
}

// The value of a cell before a job wrote its mode there.
constexpr std::uint32_t kNoMode = ~std::uint32_t{0};

// The mode of a half that another member runs.  The first half waits until the
// second one ran, so a thief runs it.
[[nodiscard]] std::uint32_t read_mode_of_a_stolen_half(Worker& caller) noexcept {
    core::Atomic<std::uint32_t> seen{kNoMode};
    caller.join(
        [&seen](Worker& /*worker*/) noexcept {
            wait_for("the half that a thief runs", [&seen]() noexcept { return seen.load_acquire() != kNoMode; });
        },
        [&seen](Worker& /*worker*/) noexcept { seen.store_release(read_mode()); });
    return seen.load_acquire();
}

// True when each of 16 grains has the wanted mode.  Grain 0 waits until
// another member ran a grain.
[[nodiscard]] bool each_grain_has_mode(Worker& caller, std::uint32_t wanted) noexcept {
    core::Atomic<std::uint32_t> others{0};
    core::Atomic<std::uint32_t> wrong{0};
    cc::TaskScope scope{};
    auto const grain = [&others, &wrong, wanted](Worker& /*worker*/, core::GrainId at) noexcept {
        if (read_mode() != wanted) static_cast<void>(wrong.fetch_add_acq_rel(1));
        if (at.raw() == 0) {
            wait_for("a grain of another member", [&others]() noexcept { return others.load_acquire() != 0; });
        } else {
            static_cast<void>(others.fetch_add_acq_rel(1));
        }
    };
    bool const is_complete = caller.for_each_grain(scope, core::GrainPlan<1>{::fixy::ElementCount{16}}, grain).is_ok();
    return is_complete && wrong.load_acquire() == 0;
}

// The joins and the grains of a caller in Mode on the host.  A job that opens a
// scope and starts a run there gives the jobs of that run the mode of the scope, and
// the jobs after the scope have the mode of the caller again.
template <core::FpMode Mode>
void test_jobs_of_a_caller(Host const& host) {
    constexpr std::uint32_t kRounds = 25;
    std::uint32_t const inner = os::run_in_fp_mode<kUpward>([]() noexcept { return read_mode(); });
    os::run_in_fp_mode<Mode>(
        [inner](Host const& pool) noexcept {
            std::uint32_t const own = read_mode();
            auto const body = [own, inner, &pool](Worker& caller) noexcept {
                bool is_right = true;
                for (std::uint32_t round = 0; round < kRounds; ++round) {
                    is_right = is_right && read_mode_of_a_stolen_half(caller) == own;
                    is_right = is_right && each_grain_has_mode(caller, own);
                    // A worker can keep a borrow, so the body of the scope takes the host and
                    // starts a run of its own there.
                    std::uint32_t const nested = os::run_in_fp_mode<kUpward>(
                        [](Host const& host_of_run) noexcept {
                            return host_of_run.run(RunCtx{eff::testing::bg()}, [](Worker& worker) noexcept {
                                return read_mode_of_a_stolen_half(worker);
                            });
                        },
                        pool);
                    is_right = is_right && nested == inner;
                }
                return is_right && read_mode() == own;
            };
            CRUCIBLE_TEST_ASSERT(kTest, pool.run(RunCtx{eff::testing::bg()}, body));
            CRUCIBLE_TEST_ASSERT(kTest, read_mode() == own);
        },
        host);
}

// True when the halves and the grains of one run of the calling thread have the
// wanted mode.
[[nodiscard]] bool each_job_of_a_run_has_mode(Host const& host, std::uint32_t wanted) noexcept {
    return host.run(RunCtx{eff::testing::bg()}, [wanted](Worker& caller) noexcept {
        return read_mode_of_a_stolen_half(caller) == wanted && each_grain_has_mode(caller, wanted);
    });
}

// Foreign code writes the register between two runs, with no frame of the base.
// Each run reads the register at its start, so the jobs of the second run have
// the mode after the write, and the jobs of the third one have the mode of
// before again.
void test_a_foreign_write_between_two_runs(Host const& host) {
    std::uint32_t const before = read_mode();
    CRUCIBLE_TEST_ASSERT(kTest, each_job_of_a_run_has_mode(host, before));
    ::foreign_fp::write_from_outside(::foreign_fp::kSetFlush);
    std::uint32_t const after = read_mode();
    bool const has_mode_after = each_job_of_a_run_has_mode(host, after);
    ::foreign_fp::write_from_outside(::foreign_fp::kClearFlush);
    CRUCIBLE_TEST_ASSERT(kTest, after != before && has_mode_after);
    CRUCIBLE_TEST_ASSERT(kTest, read_mode() == before && each_job_of_a_run_has_mode(host, before));
}

// A thread starts in the mode of its starter.
void test_a_thread_starts_in_the_mode_of_its_starter() {
    os::run_in_fp_mode<kUpward>([]() noexcept {
        auto [beside, own] = ::fixy::thread::run_beside(
                                 ::pool_host_rig::HostCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                 []() noexcept { return read_mode(); }, []() noexcept { return read_mode(); })
                                 .expect("the test starts its thread");
        CRUCIBLE_TEST_ASSERT(kTest, beside == own && own == (kKeepsResult | kKeepsInput | kRoundsUp));
    });
}

// Each check on one host, for a caller of each mode.
void test_a_host(Host const& host, ::fixy::TextView start) {
    test_jobs_of_a_caller<core::kFpModeIeee>(host);
    test_jobs_of_a_caller<core::kFpModeFlushToZero>(host);
    test_jobs_of_a_caller<kUpward>(host);
    test_a_foreign_write_between_two_runs(host);
    ::fixy::check::pass(kTest, "  seats that started {}: each job has the mode of its giver\n", start);
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_pool_fp_mode:\n");
    test_a_thread_starts_in_the_mode_of_its_starter();
    {
        ::fixy::Box<Host> const host = ::pool_host_rig::mint_host();
        test_a_host(*host, "in the mode of the base");
    }
    ::fixy::Box<Host> const flushed =
        os::run_in_fp_mode<core::kFpModeFlushToZero>([]() noexcept { return ::pool_host_rig::mint_host(); });
    test_a_host(*flushed, "under a flush");
    ::fixy::check::pass(kTest, "test_pool_fp_mode: ALL PASSED\n");
    return 0;
}
