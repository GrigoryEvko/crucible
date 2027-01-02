// The threads of a program with no C library (test/bare/BareThreads.cpp), through the thread door of fixy.  The
// first argument names the case:
//
//   threads    the bodies and their values, the thread storage, the CPUs, the floating-point mode, the hooks of
//              the end, the refused starts and the kept threads
//   spill      a body that overflows its stack by less than the bytes of its signal stack
//   handler    a body that overflows its stack, and a handler that then overflows the signal stack.  The kernel ends
//              the process, and the lower thread keeps its thread storage
//   memory     many threads at one time, and the memory that stays behind them.  The case reads the anonymous
//              memory of the process from the kernel.  Under qemu user mode that is the memory of the emulator, so
//              the case gives the skip code 77 there
//   faults     a kernel that refuses a start, an unmap, a map or the read of the CPUs, and a starter with a real-time
//              policy (test/bare/KernelFaults.h).  The case gives the skip code 77 under qemu user mode, which has no
//              filter of system calls
//   overflow   a body that overflows its stack, whose fault the handler of the base reports on the signal stack.
//              The kernel gives a later block the next lower addresses, so a second thread stands below the first
//              one.  It watches its thread storage, which an overflow with no guard writes first

#include "../door_keys.h"
#include "BareLibrary.h"
#include "KernelFaults.h"
#include "NumberBehind.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/ParkedThreads.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Signal.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/ThreadSlot.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>
#include <foundation/os/FpControl.h>
#include <foundation/os/ThreadExit.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace bare = ::crucible::test::bare;
namespace eff = ::foundation::effects;
namespace os = ::foundation::os;
using ::fixy::thread::BesideCount;
using ::fixy::thread::BesideIndex;
using ::fixy::thread::run_beside_each;
using ::fixy::thread::run_joined;
using ::fixy::thread::ThreadOptions;
using ::foundation::algebra::lattices::AffinityMask;

using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
[[nodiscard]] constexpr WorkerCtx grant_worker() noexcept { return WorkerCtx{eff::testing::bg()}; }
using WaitCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
[[nodiscard]] constexpr WaitCtx grant_wait() noexcept { return WaitCtx{eff::testing::bg()}; }
[[nodiscard]] constexpr ::fixy::ColdInitCtx grant_startup() noexcept {
    return ::fixy::ColdInitCtx{eff::testing::init()};
}
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;
constexpr std::uint8_t kSkipped = 77;

// The CPUs of the calling thread.
[[nodiscard]] AffinityMask read_own_cpus() noexcept {
    return ::fixy::sched::read_affinity(grant_startup(),
                                        crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>)
        .expect("the kernel gives the CPUs of a thread");
}

// A cell with a value in the program file, and one with zeros.
constinit thread_local std::uint64_t cell_with_a_value = 77;
constinit thread_local ::fixy::FixedArray<std::uint64_t, 16> cells_with_zeros{};

void test_the_bodies_give_their_values() noexcept {
    std::uint64_t const factor = 6;
    auto const [first, second, third] =
        run_joined(
            grant_worker(), ThreadOptions{}, [&factor]() noexcept { return factor * 7; }, []() noexcept { return 'b'; },
            []() noexcept { return std::uint64_t{3}; })
            .expect("the kernel starts three threads");
    CRUCIBLE_FATAL_INVARIANT(first == 42 && second == 'b' && third == 3);
}

// Each thread starts with the values of the program file, also in the block of an ended thread.
void test_each_thread_has_its_own_storage() noexcept {
    bare::RandomWords const words = bare::read_guard_words();
    for (std::uint32_t round = 0; round < 8; ++round) {
        run_joined(grant_worker(), ThreadOptions{}, [&words]() noexcept {
            CRUCIBLE_FATAL_INVARIANT(cell_with_a_value == 77);
            for (std::uint64_t const word : cells_with_zeros)
                CRUCIBLE_FATAL_INVARIANT(word == 0);
            cell_with_a_value = 5;
            cells_with_zeros.fill(9);
            CRUCIBLE_FATAL_INVARIANT(bare::read_guard_words() == words);
        }).expect("the kernel starts a thread");
    }
    CRUCIBLE_FATAL_INVARIANT(cell_with_a_value == 77);
}

void test_each_thread_has_its_cpu() noexcept {
    AffinityMask const all = read_own_cpus();
    ThreadOptions const options{.affinity = all, .placement = ::fixy::thread::ThreadPlacement::OneCpuEach};
    auto const [first, second] = run_joined(
                                     grant_worker(), options, []() noexcept { return read_own_cpus(); },
                                     []() noexcept { return read_own_cpus(); })
                                     .expect("the kernel starts two threads");
    std::uint32_t count = 0;
    for ([[maybe_unused]] auto const cpu : first)
        ++count;
    CRUCIBLE_FATAL_INVARIANT(count == 1);
    std::uint32_t cpus = 0;
    for ([[maybe_unused]] auto const cpu : all)
        ++cpus;
    CRUCIBLE_FATAL_INVARIANT(cpus == 1 || first != second);
    CRUCIBLE_FATAL_INVARIANT(read_own_cpus() == all);
}

[[nodiscard]] AffinityMask mask_of(::foundation::algebra::lattices::CpuIndex cpu) noexcept {
    return ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a mask has a mask");
}

// The CPU of a thread of a call with one CPU for each thread.
[[nodiscard]] ::foundation::algebra::lattices::CpuIndex cpu_of_thread(AffinityMask const& cpus,
                                                                      std::size_t position) noexcept {
    std::size_t left = position % cpus.popcount();
    for (auto const cpu : cpus) {
        if (left == 0) return cpu;
        --left;
    }
    ::fixy::unreachable();
}

// The first CPU of the process, and the others.
struct SplitCpus final {
    AffinityMask first{};
    AffinityMask others{};
};
[[nodiscard]] SplitCpus split_own_cpus() noexcept {
    SplitCpus split{};
    for (auto const cpu : read_own_cpus()) {
        if (split.first.is_empty())
            split.first = mask_of(cpu);
        else
            split.others = ::foundation::algebra::lattices::AffinityLattice::join(split.others, mask_of(cpu));
    }
    return split;
}

// A starter on the first CPU has no CPU in common with its nine threads.  So it asks the kernel for the first ones,
// and the others take their CPUs themselves.  Each one must have its one CPU, in each call.
void test_a_starter_elsewhere_gives_each_thread_its_cpu() noexcept {
    SplitCpus const split = split_own_cpus();
    if (split.others.is_empty()) return;
    run_joined(grant_worker(), ThreadOptions{.affinity = split.first}, [&split]() noexcept {
        for (std::uint32_t round = 0; round < 20; ++round) {
            run_beside_each(
                grant_worker(),
                ThreadOptions{.affinity = split.others, .placement = ::fixy::thread::ThreadPlacement::OneCpuEach},
                BesideCount<9>::check(9).expect("the count of the test"),
                [others = split.others](BesideIndex index) noexcept {
                    CRUCIBLE_FATAL_INVARIANT(read_own_cpus() == mask_of(cpu_of_thread(others, index.raw())));
                },
                []() noexcept {})
                .expect("the kernel starts nine threads");
        }
    }).expect("the kernel starts the starter");
}

// Half of the least normal number of a float, which a thread that flushes subnormal results gives as zero.
[[nodiscard, gnu::noinline]] float halve(::fixy::Atomic<std::uint32_t> const& bits) noexcept {
    return ::fixy::bit_cast<float>(bits.load_acquire()) * 0.5F;
}

// A new thread computes in the floating-point mode of its starter.
void test_a_thread_has_the_float_mode_of_its_starter() noexcept {
    ::fixy::Atomic<std::uint32_t> const least_normal{0x00800000U};
    auto const halve_on_thread = [&least_normal]() noexcept {
        auto const [half] = run_joined(grant_worker(), ThreadOptions{}, [&least_normal]() noexcept {
                                return ::fixy::bit_cast<std::uint32_t>(halve(least_normal));
                            }).expect("the kernel starts a thread");
        return half;
    };
    std::uint32_t const flushed = os::with_fp_scope<::foundation::core::kFpModeFlushToZero>(
        [&halve_on_thread](os::FpScope<::foundation::core::kFpModeFlushToZero> const&) noexcept {
            return halve_on_thread();
        });
    CRUCIBLE_FATAL_INVARIANT(flushed == 0);
    CRUCIBLE_FATAL_INVARIANT(halve_on_thread() == 0x00400000U);
}

constinit ::fixy::Atomic<std::uint32_t> hooks_run{0};

// The hooks of the end run on the thread, before the join returns.
void test_the_hooks_of_the_end_run() noexcept {
    std::uint32_t const slots = ::foundation::live_thread_slots();
    for (std::uint32_t round = 1; round <= 3; ++round) {
        run_joined(grant_worker(), ThreadOptions{}, []() noexcept {
            static_cast<void>(::foundation::current_thread_slot());
            os::run_at_thread_exit(os::ThreadExitPlace::first_probe, [] noexcept {
                static_cast<void>(hooks_run.fetch_add_acq_rel(1));
            }).expect("the library keeps a hook");
        }).expect("the kernel starts a thread");
        CRUCIBLE_FATAL_INVARIANT(hooks_run.load_acquire() == round);
        CRUCIBLE_FATAL_INVARIANT(::foundation::live_thread_slots() == slots);
    }
}

// The bodies of Count threads, which wait until each one runs.  The threads can be more than the CPUs, so a body
// sleeps after a short spin.
template <std::size_t Count, std::size_t DeepBytes>
void run_at_one_time(ThreadOptions const& options = ThreadOptions{}) noexcept {
    ::fixy::Atomic<std::uint32_t> running{0};
    ::fixy::concurrent::EventCount all_run{};
    run_beside_each(
        grant_worker(), options, BesideCount<Count>::check(Count).expect("the count of the test"),
        [&running, &all_run](BesideIndex) noexcept {
            if (running.fetch_add_acq_rel(1) + 1 == Count) all_run.notify_all(grant_wait());
            ::fixy::concurrent::wait_for(grant_wait(), all_run,
                                         [&running]() noexcept { return running.load_acquire() == Count; });
            ::fixy::FixedArray<std::uint8_t, DeepBytes> deep{};
            deep.fill(1);
            static_cast<void>(running.load_acquire() + deep.at(::fixy::index<0>()));
        },
        []() noexcept {})
        .expect("the kernel starts each thread");
}

// The anonymous memory of the process in KiB.
[[nodiscard]] std::uint64_t read_anonymous_kibibytes() noexcept {
    auto const test = eff::testing::test();
    ::fixy::FixedText<4096> rollup{};
    os::read_file(test.io, test.block, "/proc/self/smaps_rollup", rollup).expect("the program reads its own memory");
    return bare::number_behind(rollup.view(), "Anonymous:");
}

// The addresses that the process maps, in MiB.
[[nodiscard]] std::uint64_t read_mapped_mebibytes() noexcept {
    auto const test = eff::testing::test();
    ::fixy::FixedText<8192> status{};
    os::read_file(test.io, test.block, "/proc/self/status", status).expect("the program reads its status");
    return bare::number_behind(status.view(), "VmSize:") / 1024;
}

// 200 threads are more than the blocks that the library keeps.  The first reading comes after threads that write
// little.  The next threads write 64 KiB of their stacks, and they leave at most 16 KiB for each of four kept blocks.
// The last threads have small stacks, so the count limits their kept blocks, and not the bytes.
void test_many_threads_leave_little_memory() noexcept {
    run_at_one_time<8, 1024>();
    std::uint64_t const before = read_anonymous_kibibytes();
    for (std::uint32_t round = 0; round < 3; ++round) {
        run_at_one_time<128, 1024>();
        run_at_one_time<200, 65536>();
    }
    std::uint64_t const after = read_anonymous_kibibytes();
    if (after > before + 128) ::fixy::fatal("the ended threads hold {} KiB, and before {} KiB", after, before);
    run_at_one_time<200, 1024>(ThreadOptions{.stack_bytes = 65536});
    std::uint64_t const last = read_anonymous_kibibytes();
    if (last > before + 128) ::fixy::fatal("the small threads hold {} KiB, and before {} KiB", last, before);
}

void test_a_refused_start_is_an_error() noexcept {
    auto const error_of = [](ThreadOptions const& options) noexcept {
        return run_joined(grant_worker(), options, []() noexcept {}).err();
    };
    CRUCIBLE_FATAL_INVARIANT(error_of(ThreadOptions{.stack_bytes = 1}) == ::fixy::some(os::Errno::einval));
    CRUCIBLE_FATAL_INVARIANT(error_of(ThreadOptions{.stack_bytes = std::size_t{1} << 50U})
                             == ::fixy::some(os::Errno::eagain));
    CRUCIBLE_FATAL_INVARIANT(error_of(ThreadOptions{.stack_bytes = ~std::size_t{0} - 100})
                             == ::fixy::some(os::Errno::eagain));
    CRUCIBLE_FATAL_INVARIANT(error_of(ThreadOptions{.guard_bytes = ~std::size_t{0} - 100})
                             == ::fixy::some(os::Errno::eagain));
    CRUCIBLE_FATAL_INVARIANT(error_of(ThreadOptions{}).is_none());
}

// A thread whose CPU the kernel refuses runs nothing, and neither do the others of its call.  The next call starts
// each thread.
void test_a_refused_cpu_is_an_error() noexcept {
    AffinityMask const absent =
        ::foundation::algebra::lattices::mask_of_cpu(::foundation::algebra::lattices::CpuIndex{1023U})
            .expect("a mask names 1024 CPUs");
    AffinityMask const own = read_own_cpus();
    AffinityMask first{};
    for (auto const cpu : own)
        if (first.is_empty())
            first = ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a mask has a mask");
    ThreadOptions const both{.affinity = ::foundation::algebra::lattices::AffinityLattice::join(first, absent),
                             .placement = ::fixy::thread::ThreadPlacement::OneCpuEach};
    ::fixy::Atomic<std::uint32_t> bodies{0};
    auto const make_body = [&bodies]() noexcept {
        return [&bodies]() noexcept { static_cast<void>(bodies.fetch_add_acq_rel(1)); };
    };
    for (std::uint32_t round = 0; round < 20; ++round) {
        CRUCIBLE_FATAL_INVARIANT(run_joined(grant_worker(), ThreadOptions{.affinity = absent}, make_body()).err()
                                 == ::fixy::some(os::Errno::einval));
        CRUCIBLE_FATAL_INVARIANT(run_joined(grant_worker(), both, make_body(), make_body(), make_body()).err()
                                 == ::fixy::some(os::Errno::einval));
    }
    // A starter on the first CPU has no CPU in common with the others, so it asks the kernel for them.
    AffinityMask others{};
    for (auto const cpu : own) {
        AffinityMask const one = ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a mask has a mask");
        if (one != first) others = ::foundation::algebra::lattices::AffinityLattice::join(others, one);
    }
    run_joined(grant_worker(), ThreadOptions{.affinity = first}, [&others, &absent, &make_body]() noexcept {
        for (std::uint32_t round = 0; round < 20 && !others.is_empty(); ++round) {
            CRUCIBLE_FATAL_INVARIANT(run_joined(grant_worker(), ThreadOptions{.affinity = absent}, make_body()).err()
                                     == ::fixy::some(os::Errno::einval));
            // The threads before the last CPU of the mask start, and then the kernel refuses that CPU.
            auto const started = run_beside_each(
                grant_worker(),
                ThreadOptions{.affinity = ::foundation::algebra::lattices::AffinityLattice::join(others, absent),
                              .placement = ::fixy::thread::ThreadPlacement::OneCpuEach},
                BesideCount<1024>::check(others.popcount() + std::size_t{1}).expect("a mask names 1024 CPUs"),
                [](BesideIndex) noexcept { ::fixy::fatal("a body ran in a refused call"); }, []() noexcept {});
            CRUCIBLE_FATAL_INVARIANT(started.err() == ::fixy::some(os::Errno::einval));
        }
    }).expect("the kernel starts the starter");
    CRUCIBLE_FATAL_INVARIANT(bodies.load_acquire() == 0);
    run_joined(grant_worker(), ThreadOptions{.affinity = first}, make_body(), make_body())
        .expect("the kernel starts two threads");
    CRUCIBLE_FATAL_INVARIANT(bodies.load_acquire() == 2);
}

constexpr std::size_t kMebibyte = std::size_t{1} << 20;

// Runs the body on a thread of its own, whose filters end with it.
template <class Body>
void run_with_faults(Body body) noexcept {
    run_joined(grant_worker(), ThreadOptions{}, std::move(body)).expect("the kernel starts the thread of the faults");
}

// A refused clone is the error of the start, and no body runs.  Each refused start has a stack of its own size, so no
// kept block fits the next one, and the refused ones must not pile up.  The first reading comes after one start,
// because the heap reserves its addresses with its first object.
void test_a_refused_clone_is_an_error() noexcept {
    run_with_faults([]() noexcept {
        bare::refuse_call(bare::RefusedCall::clone, os::Errno::eagain);
        auto const refuse_start_of = [](std::size_t pages) noexcept {
            auto const thread = ::fixy::thread::mint_owned_thread(
                grant_worker(), ThreadOptions{.stack_bytes = kMebibyte + pages * 4096},
                []() noexcept { ::fixy::fatal("a body ran after a refused clone"); });
            CRUCIBLE_FATAL_INVARIANT(thread.is_err());
        };
        refuse_start_of(1);
        std::uint64_t const before = read_mapped_mebibytes();
        for (std::size_t pages = 2; pages <= 200; ++pages)
            refuse_start_of(pages);
        std::uint64_t const after = read_mapped_mebibytes();
        if (after > before + 64) ::fixy::fatal("the refused starts hold {} MiB, and before {} MiB", after, before);
        auto const started = run_beside_each(
            grant_worker(), ThreadOptions{}, BesideCount<8>::check(8).expect("the count of the test"),
            [](BesideIndex) noexcept { ::fixy::fatal("a body ran after a refused clone"); }, []() noexcept {});
        CRUCIBLE_FATAL_INVARIANT(started.err() == ::fixy::some(os::Errno::eagain));
    });
}

// The blocks of a refused unmap go back with a later join.
void test_a_refused_unmap_loses_no_block() noexcept {
    std::uint64_t const before = read_mapped_mebibytes();
    run_with_faults([]() noexcept {
        bare::refuse_call(bare::RefusedCall::munmap, os::Errno::enomem);
        for (std::uint32_t round = 0; round < 4; ++round)
            run_at_one_time<16, 1024>();
    });
    run_at_one_time<1, 1024>();
    std::uint64_t const after = read_mapped_mebibytes();
    if (after > before + 64) ::fixy::fatal("the refused unmaps hold {} MiB, and before {} MiB", after, before);
}

// A kernel that refuses the read of the CPUs still gives each thread its one CPU.  The body asks for the CPU that it
// runs on, because the filter refuses the read of its mask too.
void test_a_refused_read_of_the_cpus_is_no_error() noexcept {
    SplitCpus const split = split_own_cpus();
    if (split.others.is_empty()) return;
    for (AffinityMask const& starter : ::fixy::FixedArray<AffinityMask, 2>{split.first, read_own_cpus()}) {
        run_joined(grant_worker(), ThreadOptions{.affinity = starter}, [&split]() noexcept {
            bare::refuse_call(bare::RefusedCall::sched_getaffinity, os::Errno::einval);
            for (std::uint32_t round = 0; round < 10; ++round) {
                run_beside_each(
                    grant_worker(),
                    ThreadOptions{.affinity = split.others, .placement = ::fixy::thread::ThreadPlacement::OneCpuEach},
                    BesideCount<9>::check(9).expect("the count of the test"),
                    [others = split.others](BesideIndex index) noexcept {
                        CRUCIBLE_FATAL_INVARIANT(
                            os::read_current_cpu_place().expect("the kernel gives the CPU of a thread").cpu
                            == cpu_of_thread(others, index.raw()).raw());
                    },
                    []() noexcept {})
                    .expect("the kernel starts nine threads");
            }
        }).expect("the kernel starts the thread of the faults");
    }
}

// A thread of a real-time starter gets the ordinary policy.  The starter has the policy SCHED_BATCH, which a new thread
// takes over, and the kernel tells the door that it is a real-time one.
void test_a_thread_of_a_real_time_starter_is_ordinary() noexcept {
    run_with_faults([]() noexcept {
        bare::take_batch_policy();
        auto const policy_on_thread = []() noexcept {
            auto const [policy] = run_joined(grant_worker(), ThreadOptions{}, []() noexcept {
                                      return bare::read_policy();
                                  }).expect("the kernel starts a thread");
            return policy;
        };
        CRUCIBLE_FATAL_INVARIANT(policy_on_thread() == bare::kBatchPolicy);
        bare::claim_real_time_policy();
        CRUCIBLE_FATAL_INVARIANT(policy_on_thread() == bare::kOrdinaryPolicy);
    });
}

// Four blocks of 1 GiB are more than the limit of the kept bytes, so they go back.
void test_large_blocks_do_not_stay() noexcept {
    std::uint64_t const before = read_mapped_mebibytes();
    run_beside_each(
        grant_worker(), ThreadOptions{.stack_bytes = 1024 * kMebibyte},
        BesideCount<4>::check(4).expect("the count of the test"), [](BesideIndex) noexcept {}, []() noexcept {})
        .expect("the kernel starts four threads");
    std::uint64_t const after = read_mapped_mebibytes();
    if (after > before + 64) ::fixy::fatal("the ended threads hold {} MiB, and before {} MiB", after, before);
}

// The process may map 8 MiB more, and its four kept blocks hold more than 32 MiB.  So a start with a stack of 16 MiB
// takes their addresses.
void test_a_start_takes_the_room_of_the_kept_blocks() noexcept {
    run_at_one_time<4, 1024>();
    bare::limit_address_space((read_mapped_mebibytes() + 8) * kMebibyte);
    auto const error = run_joined(grant_worker(), ThreadOptions{.stack_bytes = 16 * kMebibyte}, []() noexcept {}).err();
    bare::limit_address_space(bare::kNoLimit);
    CRUCIBLE_FATAL_INVARIANT(error.is_none());
}

void test_kept_threads_serve_their_calls() noexcept {
    auto threads = ::fixy::thread::mint_parked_threads<4>(grant_worker(), ThreadOptions{});
    std::uint64_t sum = 0;
    for (std::uint64_t call = 0; call < 200; ++call) {
        auto const [first, second] =
            run_joined(
                grant_worker(), threads, [call]() noexcept { return call; }, [call]() noexcept { return call * 2; })
                .expect("the owner gives each body a thread");
        sum += first + second;
    }
    CRUCIBLE_FATAL_INVARIANT(sum == std::uint64_t{3} * 199 * 200 / 2);
}

// A cell at the top of the block of each thread, and what the lower thread saw of its own one.
constexpr std::uint64_t kUnwritten = 0x5afe5afe5afe5afe;
constinit thread_local ::fixy::Atomic<std::uint64_t> watched_cell{kUnwritten};
constinit ::fixy::Atomic<bool> is_watching{false};
constinit ::fixy::Atomic<bool> is_lower_thread_written{false};

// The report of the handler, which the kernel calls on the signal stack of the thread.
void report_the_fault(int signal_number) noexcept {
    if (is_lower_thread_written.load_acquire())
        ::fixy::report(::fixy::Sink::Err, "bare: the overflow wrote into the block of the lower thread\n");
    else
        ::fixy::report(::fixy::Sink::Err, "bare: the handler sees the signal {} on its own stack\n", signal_number);
}

using Frame = ::fixy::FixedArray<std::uint64_t, 128>;
constinit ::fixy::Atomic<std::uint64_t> overflow_limit{~std::uint64_t{0}};
[[gnu::noinline]] std::uint64_t overflow_stack(std::uint64_t depth, Frame const& caller) noexcept {
    ::fixy::Index<128> const place = ::fixy::Index<128>::check(depth % 128).expect("a word of the frame");
    Frame kept{};
    kept.set(place, depth ^ caller.at(place));
    if (depth == overflow_limit.load_acquire()) return 0;
    return overflow_stack(depth + 1, kept) + kept.at(place);
}

// A handler of a fault that overflows the signal stack.
void overflow_in_the_handler(int signal_number) noexcept {
    if (signal_number == 11) static_cast<void>(overflow_stack(0, Frame{}));
}

// Waits until an overflow writes the cell of the calling thread, and tells it.
void watch_own_cell() noexcept {
    is_watching.store_release(true);
    while (watched_cell.load_acquire() == kUnwritten)
        CRUCIBLE_SPIN_PAUSE;
    is_lower_thread_written.store_release(true);
}
void overflow_beside_a_watcher() noexcept {
    while (!is_watching.load_acquire())
        CRUCIBLE_SPIN_PAUSE;
    static_cast<void>(overflow_stack(0, Frame{}));
}

}  // namespace

std::uint8_t crucible::test::bare::run_bare_program() noexcept {
    ::fixy::TextView const wanted = argument_at(1).value_or(::fixy::TextView{"threads"});
    if (wanted == ::fixy::TextView{"overflow"}) {
        ::fixy::signal::install_fatal_handlers(grant_startup(), &report_the_fault)
            .expect("the kernel takes the handlers");
        run_joined(
            grant_worker(), ThreadOptions{}, []() noexcept { overflow_beside_a_watcher(); },
            []() noexcept { watch_own_cell(); })
            .expect("the kernel starts two threads");
        return 1;
    }
    if (wanted == ::fixy::TextView{"handler"}) {
        ::fixy::signal::install_fatal_handlers(grant_startup(), &overflow_in_the_handler)
            .expect("the kernel takes the handlers");
        // The storage of the second thread is not whole after such a write, so the third one ends the process.
        run_joined(
            grant_worker(), ThreadOptions{}, []() noexcept { overflow_beside_a_watcher(); },
            []() noexcept { watch_own_cell(); },
            []() noexcept {
                while (!is_lower_thread_written.load_acquire())
                    CRUCIBLE_SPIN_PAUSE;
                ::fixy::fatal("the handler wrote into the block of the lower thread");
            })
            .expect("the kernel starts three threads");
        return 1;
    }
    if (wanted == ::fixy::TextView{"spill"}) {
        ::fixy::signal::install_fatal_handlers(grant_startup(), &report_the_fault)
            .expect("the kernel takes the handlers");
        // Each frame has more than 1 KiB, so 128 frames pass the end of a stack of 64 KiB by 64 KiB or more.
        overflow_limit.store_release(128);
        run_joined(grant_worker(), ThreadOptions{.stack_bytes = 65536}, []() noexcept {
            static_cast<void>(overflow_stack(0, Frame{}));
        }).expect("the kernel starts a thread");
        return 1;
    }
    if (wanted == ::fixy::TextView{"faults"}) {
        if constexpr (kIsUnderEmulator) {
            ::fixy::report(::fixy::Sink::Out, "[skipped] the emulator has no filter of system calls\n");
            return kSkipped;
        }
        test_a_refused_clone_is_an_error();
        test_a_refused_unmap_loses_no_block();
        test_a_refused_read_of_the_cpus_is_no_error();
        test_a_thread_of_a_real_time_starter_is_ordinary();
        test_large_blocks_do_not_stay();
        test_a_start_takes_the_room_of_the_kept_blocks();
        ::fixy::report(::fixy::Sink::Out, "test_bare_threads: the tests with faults passed\n");
        return 0;
    }
    if (wanted == ::fixy::TextView{"memory"}) {
        if constexpr (kIsUnderEmulator) {
            ::fixy::report(::fixy::Sink::Out, "[skipped] the kernel gives the memory of the emulator\n");
            return kSkipped;
        }
        test_many_threads_leave_little_memory();
        ::fixy::report(::fixy::Sink::Out, "test_bare_threads: the memory test passed\n");
        return 0;
    }
    test_the_bodies_give_their_values();
    test_each_thread_has_its_own_storage();
    test_each_thread_has_its_cpu();
    test_a_starter_elsewhere_gives_each_thread_its_cpu();
    test_a_thread_has_the_float_mode_of_its_starter();
    test_the_hooks_of_the_end_run();
    test_a_refused_start_is_an_error();
    test_a_refused_cpu_is_an_error();
    test_kept_threads_serve_their_calls();
    ::fixy::report(::fixy::Sink::Out, "test_bare_threads: all tests passed\n");
    return 0;
}
