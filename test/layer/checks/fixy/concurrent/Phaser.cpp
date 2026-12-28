// The compile-time checks of fixy/concurrent/Phaser.h.

#include <fixy/concurrent/Phaser.h>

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

namespace fixy::concurrent::detail::phaser_checks {

// A context that a phaser with the policy Spin admits.
using CheckCtx = ::foundation::effects::Ctx<::foundation::effects::Bg,
                                            ::foundation::effects::Row<::foundation::effects::Effect::Bg>>;
struct CheckBrand final {};
using CheckPhaser = Phaser<Spin, 4, CheckBrand>;
using Seat = CheckPhaser::Seat;
using Child = decltype(std::declval<Seat&>().split());
using Grandchild = decltype(std::declval<Child&>().split());

// A seat ends only where its party leaves (the end of a seat): it is linear, it owes a
// consume, and the drop door does not end it.  It has the size of its binding, its shard and
// its phase.  run_beside_rights takes it as the right of a thread.
template <class Right>
inline constexpr bool ends_only_at_a_leave =
    ::foundation::linear::is_linear_v<Right> && ::foundation::linear::owes_consume_at_end(^^Right)
    && !::foundation::linear::DroppableLinear<Right> && sizeof(Right) == 16 && ::fixy::thread::ThreadRight<Right>;
static_assert(ends_only_at_a_leave<Seat> && ends_only_at_a_leave<Child> && ends_only_at_a_leave<Grandchild>);

// Each generation has a type of its own, so the proof of a child is no proof of its parent (the
// seats).  Two children of one seat have one type.
static_assert(!std::same_as<Seat, Child> && !std::same_as<Child, Grandchild> && !std::same_as<Seat, Grandchild>);

// A named seat splits, and it arrives and stays.  A seat that the caller gives up only
// arrives and leaves, and it gives the proof of its end.
template <class Right>
concept Splits = requires(Right right) { static_cast<Right>(right).split(); };
template <class Right>
concept ArrivesAndStays =
    requires(Right right, CheckCtx const& ctx) { static_cast<Right>(right).arrive_and_wait(ctx); };
template <class Right>
concept ArrivesAndLeaves = requires(Right right, CheckCtx const& ctx) {
    {
        static_cast<Right>(right).arrive_and_leave(ctx)
    } -> std::same_as<::foundation::EndProof<std::remove_cvref_t<Right>>>;
};
static_assert(Splits<Seat&> && ArrivesAndStays<Seat&> && !ArrivesAndLeaves<Seat&>);
static_assert(!Splits<Seat&&> && !ArrivesAndStays<Seat&&> && ArrivesAndLeaves<Seat&&>);
static_assert(Splits<Child&> && !ArrivesAndLeaves<Child&> && ArrivesAndLeaves<Child&&>);

// Only the scope mint builds a phaser (the seats).
static_assert(!std::is_constructible_v<CheckPhaser, ::foundation::core::View<std::uint32_t const>>
              && !std::is_default_constructible_v<CheckPhaser> && !std::is_move_constructible_v<CheckPhaser>);

// The phaser has a line for the counts of each shard and of the shards, for the phase, and for the
// release word and the event count of each shard, and then its groups.
static_assert(sizeof(phaser::CountLine) == 64 && sizeof(phaser::PhaseLine) == 64
              && sizeof(phaser::CompletionLine) == 64);
static_assert(sizeof(CheckPhaser) == (4 + 1 + 1 + 4 + 4) * 64 + 64);

// A phaser with the most first parties fits a frame, and no phaser has more (the count of the
// slots of fixy/concurrent/SlotScope.h).
template <std::size_t Parties>
concept HasAPhaser = requires { typename Phaser<Spin, Parties, CheckBrand>; };
static_assert(HasAPhaser<1024> && !HasAPhaser<1025> && !HasAPhaser<0>);
static_assert(sizeof(Phaser<Spin, 1024, CheckBrand>) < std::size_t{256} << 10);

}  // namespace fixy::concurrent::detail::phaser_checks
