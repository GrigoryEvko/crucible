// The compile-time checks of fixy/concurrent/Barrier.h.

#include <fixy/concurrent/Barrier.h>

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

namespace fixy::concurrent::detail::barrier_checks {

// A context that a barrier with the policy Spin admits.
using CheckCtx = ::foundation::effects::Ctx<::foundation::effects::Bg,
                                            ::foundation::effects::Row<::foundation::effects::Effect::Bg>>;
struct CheckBrand final {};
using Tree = TreeBarrier<Spin, 4, CheckBrand>;
using Central = CentralBarrier<Spin, 4, CheckBrand>;

// A seat ends only at an arrival (the end of a seat): it is linear, it owes a consume, and
// the drop door does not end it.  It has the size of its binding, its slot and its count.
// run_beside_rights takes it as the right of a thread.
template <class Seat>
inline constexpr bool ends_only_at_an_arrival =
    ::foundation::linear::is_linear_v<Seat> && ::foundation::linear::owes_consume_at_end(^^Seat)
    && !::foundation::linear::DroppableLinear<Seat> && sizeof(Seat) == 16 && ::fixy::thread::ThreadRight<Seat>;
static_assert(ends_only_at_an_arrival<Tree::Seat> && ends_only_at_an_arrival<Central::Seat>);

// A named seat arrives and stays.  A seat that the caller gives up arrives and ends, and it
// gives the proof of its end.
template <class Seat>
concept ArrivesAndStays = requires(Seat seat, CheckCtx const& ctx) { static_cast<Seat>(seat).arrive_and_wait(ctx); };
template <class Seat>
concept ArrivesAndEnds = requires(Seat seat, CheckCtx const& ctx) {
    { static_cast<Seat>(seat).arrive_and_end(ctx) } -> std::same_as<::foundation::EndProof<std::remove_cvref_t<Seat>>>;
};
template <class Seat>
inline constexpr bool has_one_door_for_each_state =
    ArrivesAndStays<Seat&> && !ArrivesAndStays<Seat&&> && ArrivesAndEnds<Seat&&> && !ArrivesAndEnds<Seat&>;
static_assert(has_one_door_for_each_state<Tree::Seat> && has_one_door_for_each_state<Central::Seat>);

// Only a scope mint builds a barrier (the seats).
template <class Barrier>
inline constexpr bool is_built_only_by_a_mint =
    !std::is_constructible_v<Barrier, ::foundation::core::View<std::uint32_t const>>
    && !std::is_default_constructible_v<Barrier> && !std::is_move_constructible_v<Barrier>;
static_assert(is_built_only_by_a_mint<Tree> && is_built_only_by_a_mint<Central>);

// The tree barrier has a line for the arrivals of each slot, for the release of each group and of
// the root, and for each event count, and then its shape.  The central barrier has a line for its
// counter, its release word and its event count, and then the count of its participants.
static_assert(sizeof(barrier::ArrivalLine) == 64 && sizeof(barrier::ReleaseLine) == 64
              && sizeof(barrier::CountLine) == 64);
static_assert(sizeof(Tree) == (4 + 5 + 5) * 64 + 128 && sizeof(Central) == 4 * 64);

// A barrier with the most slots fits a frame, and no barrier has more (the count of the slots
// of fixy/concurrent/SlotScope.h).
template <std::size_t Slots>
concept HasATree = requires { typename TreeBarrier<Spin, Slots, CheckBrand>; };
template <std::size_t Slots>
concept HasACentral = requires { typename CentralBarrier<Spin, Slots, CheckBrand>; };
static_assert(HasATree<1024> && !HasATree<1025> && !HasATree<0>);
static_assert(HasACentral<1024> && !HasACentral<1025> && !HasACentral<0>);
static_assert(sizeof(TreeBarrier<Spin, 1024, CheckBrand>) < std::size_t{256} << 10);

}  // namespace fixy::concurrent::detail::barrier_checks
