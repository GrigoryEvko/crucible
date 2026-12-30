#pragma once

// A storm of events from some threads at one time, for a test of the counts of a sense.
//
// The kernel skips the run of a BPF program that is busy on its CPU.  Threads that share one
// CPU make that often, because one of them can lose the CPU inside of a program.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Sched.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Effect.h>

#include "sense_hub_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test {

// The threads of a storm.
inline constexpr std::size_t kStormThreads = 8;

// The CPUs of the threads of a storm.
enum class StormCpus : std::uint8_t {
    // All threads share one CPU.  So the scheduler takes it from a thread at each place of
    // a call, also inside of a program that runs with preemption on.
    one = 1,
    // Each thread runs where the scheduler puts it.  So some programs write the same
    // counter at one time.
    each,
};

// Each of kStormThreads threads calls make_event the number of times calls, on cpus.  A copy of
// make_event lives in each thread.
template <class MakeEvent>
void make_storm(std::uint64_t calls, StormCpus cpus, MakeEvent make_event) noexcept {
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    ::fixy::thread::ThreadOptions options{};
    if (cpus == StormCpus::one) {
        ::fixy::CpuIndex const cpu = ::fixy::sched::read_current_cpu(kTest).expect("the kernel gives the current CPU");
        options.affinity = ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("the CPU has a mask");
    }
    ::fixy::FixedList<::fixy::thread::OwnedThread, kStormThreads> threads{};
    for (std::size_t made = 0; made < kStormThreads; ++made) {
        ::fixy::thread::OwnedThread thread =
            ::fixy::thread::mint_owned_thread(background, options, [calls, make_event]() noexcept {
                for (std::uint64_t call = 0; call < calls; ++call)
                    make_event();
            }).expect("the thread starts");
        CRUCIBLE_TEST_ASSERT(kTest, threads.append(std::move(thread)).is_ok());
    }
    // The end of the list joins each thread.
}

}  // namespace crucible::test
