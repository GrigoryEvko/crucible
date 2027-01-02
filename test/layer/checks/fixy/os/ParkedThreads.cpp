// The compile-time checks of fixy/os/ParkedThreads.h: who can use an owner, and the lines of a
// seat and of a call.

#include <fixy/os/ParkedThreads.h>

#include <fixy/Ctx.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/effects/Ctx.h>

#include <type_traits>

namespace fixy::thread::parked_threads_checks {

using Owner = ParkedThreads<4>;

// One thread uses the owner, and the owner stays at its address (the life).
static_assert(!::foundation::transfer::Sendable<Owner>);
static_assert(!::foundation::transfer::Sendable<Owner&>);
static_assert(!::foundation::transfer::Shareable<Owner>);
static_assert(!::foundation::transfer::Synchronized<Owner>);
static_assert(!std::is_copy_constructible_v<Owner> && !std::is_move_constructible_v<Owner>);

// A claim is linear, and it stays on the thread of its call.
using Claim = detail::ParkedSeat::Claim;
static_assert(::foundation::linear::is_linear_v<Claim>);
static_assert(!::foundation::transfer::Sendable<Claim>);
static_assert(!std::is_copy_constructible_v<Claim> && !std::is_move_assignable_v<Claim>);

// The thread and the call share the seat and the call, whose turns order them.
static_assert(::foundation::transfer::Synchronized<detail::ParkedSeat>);
static_assert(::foundation::transfer::Synchronized<detail::ParkedCall>);

// The mint asks for the authority to start threads and for a seat.
static_assert(CtxParksThreads<BgLoadCtx, 1> && !CtxParksThreads<BgLoadCtx, 0>);
static_assert(!CtxParksThreads<BgLoadCtx, ::foundation::algebra::lattices::cpu_capacity + 1>);

// Six lines for each seat (the memory), so the thread of one seat writes no line of another one.
static_assert(sizeof(detail::ParkedSeat) == 384 && alignof(detail::ParkedSeat) == 64);

// One line for a call, so the threads that count their ends write no line of a different object.
static_assert(sizeof(detail::ParkedCall) == 64 && alignof(detail::ParkedCall) == 64);

}  // namespace fixy::thread::parked_threads_checks
