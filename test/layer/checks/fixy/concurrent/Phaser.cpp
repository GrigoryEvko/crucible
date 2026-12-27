// The compile-time checks of fixy/concurrent/Phaser.h.

#include <fixy/concurrent/Phaser.h>

#include <fixy/concurrent/EventCount.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>

namespace fixy::concurrent::detail::phaser_checks {

// A context that a phaser with the policy Spin admits.
using CheckCtx = ::foundation::effects::Ctx<::foundation::effects::Bg,
                                            ::foundation::effects::Row<::foundation::effects::Effect::Bg>>;
using Seat = Phaser<Spin, 4>::Seat;

// A seat ends only where its party leaves (the end of a seat): it is linear, it owes a
// consume, and the drop door does not end it.  It has the size of its binding, its shard and
// its phase.
static_assert(::foundation::linear::is_linear_v<Seat> && ::foundation::linear::owes_consume_at_end(^^Seat)
              && !::foundation::linear::DroppableLinear<Seat> && sizeof(Seat) == 16);

// A named seat splits, and it arrives and stays.  A seat that the caller gives up only
// arrives and leaves.
template <class Right>
concept Splits = requires(Right right) { static_cast<Right>(right).split(); };
template <class Right>
concept ArrivesAndStays =
    requires(Right right, CheckCtx const& ctx) { static_cast<Right>(right).arrive_and_wait(ctx); };
template <class Right>
concept ArrivesAndLeaves =
    requires(Right right, CheckCtx const& ctx) { static_cast<Right>(right).arrive_and_leave(ctx); };
static_assert(Splits<Seat&> && ArrivesAndStays<Seat&> && !ArrivesAndLeaves<Seat&>);
static_assert(!Splits<Seat&&> && !ArrivesAndStays<Seat&&> && ArrivesAndLeaves<Seat&&>);

}  // namespace fixy::concurrent::detail::phaser_checks
