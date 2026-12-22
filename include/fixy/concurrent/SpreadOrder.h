#pragma once

// The order of the workers of a pool that spreads a call over the dies of the
// host: MemberOrder::spread of fixy/concurrent/CallShape.h.
//
//   build_spread_seats(alloc, topology, trust, cpus, places)
//                                   // the seats, or none for a host with no
//                                   // trusted unit
//   pick_spread_member(seats, start, step)
//                                   // the worker that a call names at a step
//
// Reason
//   A die reads the memory through a link of its own, and some cores fill that
//   link.  So the members of a call that sit on one die share one link, and the
//   same count of members on more dies reads more together.  Each die also has
//   L3 caches of its own, so a spread call holds more of its set in them.
//
// Units
//   A unit is a die of a node when the trust of each core holds the die level.
//   Else it is an L3 group, when the trust of each core holds that level.  With
//   neither there is no seat, and a pool names its members near first.
//
// Sequence
//   The workers of a unit get rounds: the first worker of each L3 group of the
//   unit in turn, then the second one of each group, and so on.  The sequence
//   holds the workers of a node next to each other, round after round, and in
//   each round one worker of each unit, in the order of the workers.  A unit
//   with no worker left has no part in a round.
//
//   A call goes round the sequence of the node of its start worker, from the
//   next place on.  Then it goes on through the other nodes, and the start
//   worker comes last.  So on a node of units with one count of workers, the
//   start worker and the first members of a call are as many on each unit, with
//   a difference of at most one.  The order depends on the start worker and on
//   the plan alone.
//
// Node of the memory
//   The order takes the node of the start worker first, because it assumes that
//   the pages of the set lie there: the thread that writes a page first gets it
//   on its own node, and the caller writes most sets first.  A set with its
//   pages on another node makes a call slower and changes no bit of a result.
//   When a region names the node of its pages, the pool gives a start worker of
//   that node, and nothing else changes here.
//
// Small pools
//   The order picks among the workers of the pool.  A plan of few workers takes
//   the nearest cores (the choice of the CPUs of fixy/concurrent/WorkerPlan.h),
//   so they lie on few dies, and the order has nothing to spread.
//
// The bodies are in src/fixy/concurrent/SpreadOrder.cpp, because a pool computes
// its seats one time, and a spread call reads some hundred KiB for each step.

#include <fixy/Core.h>
#include <fixy/concurrent/SleepRoster.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Topology.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace fixy::concurrent {

// The entry k of the seats: the worker at the place k of the sequence, and the
// place of the worker k, whose node has the places [low, end).
struct SpreadSeat {
    std::uint16_t member = 0;
    std::uint16_t place = 0;
    std::uint16_t low = 0;
    std::uint16_t end = 0;
};

// The seats of the workers of a plan (the sequence), or no seat for a host with
// no trusted unit (the units).  cpus and places hold one element for each worker,
// and the workers of a node, and those of an L3 group, are next to each other, as
// in a steal order.  Complexity: O(n * u) for the n workers and the u units and
// rounds of a node, one time.
[[nodiscard]] HeapArray<SpreadSeat> build_spread_seats(::foundation::effects::cap::Alloc alloc,
                                                       ::fixy::topology::Topology const& topology,
                                                       ::fixy::topology::HostTrust const& trust,
                                                       View<::fixy::topology::CpuIndex const> cpus,
                                                       View<WorkerPlace const> places) noexcept;

// The worker that a call from start names at the step (the sequence).  The step 0
// gives the next worker after start, and the last step gives start itself.  Both
// start and step are less than the count of the seats.  Complexity: O(1).
[[nodiscard]] RosterWorker pick_spread_member(View<SpreadSeat const> seats, RosterWorker start,
                                              std::uint32_t step) noexcept;

}  // namespace fixy::concurrent
