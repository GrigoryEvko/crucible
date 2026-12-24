#pragma once

// The options of a thread that runs on the CPU of its caller.
//
//   options_on_this_cpu()   the options of a thread with the one CPU on which the
//                           calling thread runs at the call
//
// A thread that ends leaves its heap on the orphan stack of its NUMA node, and a thread
// adopts only an orphan of its own node.  So a test that speaks about an orphan runs
// each of its threads with one value of these options.  A child of a fork can run on a
// different CPU than its parent.  Such a test reads the options one time, before the
// fork, and gives them to the child.

#include <fixy/os/ThreadTasks.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Convert.h>
#include <foundation/os/Vdso.h>

#include <cstdint>

[[nodiscard]] inline ::fixy::thread::ThreadOptions options_on_this_cpu() noexcept {
    std::uint32_t const cpu =
        ::foundation::os::read_current_cpu_place().expect("the host names the CPU of the calling thread").cpu;
    return ::fixy::thread::ThreadOptions{
        .affinity = ::foundation::algebra::lattices::AffinityMask::single(
            ::foundation::core::narrow<std::uint16_t>(cpu).expect("a CPU of the host fits the mask"))};
}
