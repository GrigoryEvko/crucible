// The compile-time checks of fixy/concurrent/CountLatch.h.

#include <fixy/concurrent/CountLatch.h>

#include <fixy/concurrent/EventCount.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::concurrent::detail::count_latch_checks {

// A context that a latch with the policy Spin admits.
using CheckCtx = ::foundation::effects::Ctx<::foundation::effects::Bg,
                                            ::foundation::effects::Row<::foundation::effects::Effect::Bg>>;
struct CheckBrand final {};
using Latch = CountLatch<Spin, 4, CheckBrand>;
using Arrival = Latch::Arrival;

// An arrival ends only where it arrives (the end of an arrival): it is linear, it owes a
// consume, and the drop door does not end it.  It has the size of its binding and its slot.
static_assert(::foundation::linear::is_linear_v<Arrival> && ::foundation::linear::owes_consume_at_end(^^Arrival)
              && !::foundation::linear::DroppableLinear<Arrival> && sizeof(Arrival) == 16);

// run_beside_rights takes an arrival as the right of a thread.
static_assert(::fixy::thread::ThreadRight<Arrival>);

// Only an arrival that the caller gives up arrives, and it gives the proof of its end.
template <class Right>
concept Arrives = requires(Right right, CheckCtx const& ctx) {
    { static_cast<Right>(right).arrive(ctx) } -> std::same_as<::foundation::EndProof<Arrival>>;
};
static_assert(Arrives<Arrival&&> && !Arrives<Arrival&>);

// The proof of an arrival at a latch of a different brand has a different type.
struct OtherBrand final {};
static_assert(
    !std::same_as<::foundation::EndProof<Arrival>, ::foundation::EndProof<CountLatch<Spin, 4, OtherBrand>::Arrival>>);

// Only the scope mint builds a latch, and no door of a latch gives an arrival (the scope of a
// latch).
static_assert(!std::is_constructible_v<Latch, ::foundation::core::View<std::uint32_t const>>
              && !std::is_default_constructible_v<Latch> && !std::is_move_constructible_v<Latch>);

// The latch holds one line for the word of the groups and one for each group, and then its shape.
static_assert(sizeof(count_latch::CountLine) == 64 && sizeof(Latch) == 5 * 64 + 64);

// No latch has more slots than the scope admits (the count of the slots of
// fixy/concurrent/SlotScope.h).
template <std::size_t Slots>
concept HasALatch = requires { typename CountLatch<Spin, Slots, CheckBrand>; };
static_assert(HasALatch<1024> && !HasALatch<1025> && !HasALatch<0>);

}  // namespace fixy::concurrent::detail::count_latch_checks
