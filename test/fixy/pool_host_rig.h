#pragma once

// The host of the tests of the parallel loops of fixy/concurrent/Spawn.h: a
// PoolHost of eight seats and four caller slots, which a test holds in its
// frame.  The independent parts of a loop run on its seats and on the calling
// thread, which claims a caller slot.  The host holds borrows of its pool, so
// no object of static storage holds it.

#include <fixy/Core.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/Spawn.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace pool_host_rig {

namespace eff = ::foundation::effects;

inline constexpr std::size_t kSeats = 8;
inline constexpr std::size_t kSlots = 4;

using Host = ::fixy::concurrent::PoolHost<kSeats, kSlots>;

// The context of the mint of the host: it starts threads, takes heap
// storage, and owns the futex and Nondet of the pool.
using HostCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// A host of the test on a flat plan: the seats are one group of one node, with
// no CPU of their own.
[[nodiscard]] inline ::fixy::Box<Host> mint_host() noexcept {
    return ::fixy::concurrent::mint_pool_host<kSeats, kSlots>(
               HostCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
               ::fixy::concurrent::WorkerPlan<kSeats>::flat(::fixy::concurrent::WorkerCount{kSeats}))
        .expect("the test starts each seat of its host");
}

}  // namespace pool_host_rig
