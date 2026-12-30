#pragma once

// The CPUs of the threads of one call that talk to each other.
//
//   place_talking_threads(claims, host, trust, starter, places)
//                    writes the place of each thread and gives the claim of its
//                    cores
//
// The thread door of fixy/os/ThreadTasks.h calls it before it starts the threads
// of a call, and it holds the claim until the threads ended.
//
// Reason
//     Linux wakes a thread on the CPU where it slept, or near it.  It looks for an
//     idle CPU only in one L3 group, and a CPU can be taken while that group is full
//     and another one has idle CPUs.  Two threads that talk then share one CPU, and
//     one of them waits for a time slice of some milliseconds.  When a group of
//     threads has a mask of one L3 group with a core for each of them, each wake
//     finds an idle CPU of the mask, and the data stays in one cache.
//
// Which threads
//     The types of the bodies tell which threads talk (fixy/os/TalkingBodies.h).  No
//     caller names a group or a CPU.
//
// Where
//     The threads of a group go to the L3 group nearest to their starter that has a
//     free core for each of them.  Linux spreads the programs of a host at their
//     start, so the starters of two programs are in general in two L3 groups.  A core
//     is free when no claim of the process holds a CPU of it (fixy/concurrent/StageCpus.h),
//     so two calls of one program do not fill one L3 group while another has room.
//
// Mask and not a pin
//     Each thread takes each CPU of its L3 group that its starter could use.  Linux
//     moves it inside of the group, so a thread of another program on one core stops
//     no thread of this one.  An isolated CPU is the exception.  Linux moves no thread
//     there, so each thread takes one CPU.  The threads take isolated CPUs only when
//     the starter has no other CPU.
//
// Group larger than an L3 group
//     The threads go to the L3 groups in the order of the bodies: as many as the one
//     with the most free cores can hold, then the rest in the same way.  So bodies
//     that stand beside each other in the call, such as the steps of a chain, stay
//     together.
//
// Fewer cores than threads
//     A group with more threads than free cores gets no place, and Linux chooses.  A
//     mask would only take CPUs away from it.  A CPU quota of a container is no such
//     case: it limits the time of the threads and not the cores.
//
// Wrong facts
//     The L3 groups come from the topology that the load of the host facts keeps, and
//     no start reads sysfs.  A virtual machine can show L3 groups that the hardware
//     does not have.  Linux in that machine looks for idle CPUs in the same groups, so
//     the threads still find an idle CPU at each wake.  Only the shared cache is lost.
//     An L3 group that the trust of the host does not hold (fixy/os/MachineModel.h)
//     gets no thread.  With no such group, and before the load, Linux chooses.

#include <fixy/concurrent/StageCpus.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Region.h>

namespace fixy::concurrent {

// The thread that starts the threads of a call: the CPUs that it can use, and the CPU
// where it runs.
struct StarterPlace {
    ::foundation::algebra::lattices::AffinityMask allowed{};
    ::foundation::algebra::lattices::CpuIndex cpu{0};
};

// Writes the place of each thread whose group has two threads or more, and claims a
// core for each of them (the rules of this header).  The caller wrote the group of
// each place.  A thread with no place keeps an empty mask.  A core that another
// thread of the process claims at the same moment is lost, and its thread gets no
// place.  Complexity: linear in the CPUs of the L3 group of the starter when it has room,
// else in the CPUs of the host, plus the square of the count of the threads.
[[nodiscard]] CpuSetClaim place_talking_threads(CpuClaims& claims, ::fixy::topology::Topology const& host,
                                                ::fixy::topology::HostTrust const& trust, StarterPlace const& starter,
                                                ::foundation::core::View<::fixy::thread::ThreadPlace> places) noexcept;

// The same for the places in the frame of an array, such as the one of
// build_fixed_array.
template <::foundation::brand::IsBrand Brand, std::size_t Extent>
[[nodiscard]] CpuSetClaim
place_talking_threads(CpuClaims& claims, ::fixy::topology::Topology const& host,
                      ::fixy::topology::HostTrust const& trust, StarterPlace const& starter,
                      ::foundation::core::ViewMut<::fixy::thread::ThreadPlace, Brand, Extent>&& places) noexcept {
    ::foundation::core::View<::fixy::thread::ThreadPlace, Extent> const run =
        ::foundation::core::detail::take_run_(places);
    return place_talking_threads(claims, host, trust, starter,
                                 ::foundation::core::View<::fixy::thread::ThreadPlace>{run});
}

}  // namespace fixy::concurrent
