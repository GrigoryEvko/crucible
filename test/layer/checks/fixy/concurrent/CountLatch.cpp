// The compile-time checks of fixy/concurrent/CountLatch.h.

#include <fixy/concurrent/CountLatch.h>

#include <fixy/concurrent/EventCount.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>

namespace fixy::concurrent::detail::count_latch_checks {

// A context that a latch with the policy Spin admits.
using CheckCtx = ::foundation::effects::Ctx<::foundation::effects::Bg,
                                            ::foundation::effects::Row<::foundation::effects::Effect::Bg>>;
using Arrival = CountLatch<Spin, 4>::Arrival;

// An arrival ends only where it arrives (the end of an arrival): it is linear, it owes a
// consume, and the drop door does not end it.  It has the size of its binding and its slot.
static_assert(::foundation::linear::is_linear_v<Arrival> && ::foundation::linear::owes_consume_at_end(^^Arrival)
              && !::foundation::linear::DroppableLinear<Arrival> && sizeof(Arrival) == 16);

// Only an arrival that the caller gives up arrives.
template <class Right>
concept Arrives = requires(Right right, CheckCtx const& ctx) { static_cast<Right>(right).arrive(ctx); };
static_assert(Arrives<Arrival&&> && !Arrives<Arrival&>);

}  // namespace fixy::concurrent::detail::count_latch_checks
