// The compile-time checks of fixy/concurrent/Barrier.h.

#include <fixy/concurrent/Barrier.h>

#include <fixy/concurrent/EventCount.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>

namespace fixy::concurrent::detail::barrier_checks {

// A context that a barrier with the policy Spin admits.
using CheckCtx = ::foundation::effects::Ctx<::foundation::effects::Bg,
                                            ::foundation::effects::Row<::foundation::effects::Effect::Bg>>;

// A seat ends only at an arrival (the end of a seat): it is linear, it owes a consume, and
// the drop door does not end it.  It has the size of its binding, its slot and its count.
template <class Seat>
inline constexpr bool ends_only_at_an_arrival =
    ::foundation::linear::is_linear_v<Seat> && ::foundation::linear::owes_consume_at_end(^^Seat)
    && !::foundation::linear::DroppableLinear<Seat> && sizeof(Seat) == 16;
static_assert(ends_only_at_an_arrival<TreeBarrier<Spin, 4>::Seat>);
static_assert(ends_only_at_an_arrival<CentralBarrier<Spin, 4>::Seat>);

// A named seat arrives and stays, and a seat that the caller gives up arrives and ends.
template <class Seat>
concept ArrivesAndStays = requires(Seat seat, CheckCtx const& ctx) { static_cast<Seat>(seat).arrive_and_wait(ctx); };
template <class Seat>
concept ArrivesAndEnds = requires(Seat seat, CheckCtx const& ctx) { static_cast<Seat>(seat).arrive_and_end(ctx); };
template <class Seat>
inline constexpr bool has_one_door_for_each_state =
    ArrivesAndStays<Seat&> && !ArrivesAndStays<Seat&&> && ArrivesAndEnds<Seat&&> && !ArrivesAndEnds<Seat&>;
static_assert(has_one_door_for_each_state<TreeBarrier<Spin, 4>::Seat>);
static_assert(has_one_door_for_each_state<CentralBarrier<Spin, 4>::Seat>);

}  // namespace fixy::concurrent::detail::barrier_checks
