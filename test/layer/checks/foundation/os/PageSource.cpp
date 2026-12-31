// The compile-time checks of foundation/os/PageSource.h.

#include <foundation/os/PageSource.h>

#include <type_traits>

namespace foundation::os {

// A reservation owns its map: it moves, it does not copy, and no assignment
// gives it a second map.
static_assert(std::is_nothrow_move_constructible_v<Reservation>);
static_assert(!std::is_copy_constructible_v<Reservation>);
static_assert(!std::is_copy_assignable_v<Reservation>);
static_assert(!std::is_move_assignable_v<Reservation>);

// A range holds no address and owns nothing, so it copies.  Only the door
// makes one: no constructor of a range from its fields is public, and its
// copy is user-provided, so std::bit_cast and std::start_lifetime_as build
// none.
static_assert(std::is_nothrow_copy_constructible_v<ReservedRange>);
static_assert(std::is_nothrow_copy_constructible_v<CommittedRange>);
static_assert(!std::is_trivially_copyable_v<ReservedRange>);
static_assert(!std::is_trivially_copyable_v<CommittedRange>);
static_assert(!std::is_implicit_lifetime_v<ReservedRange>);
static_assert(!std::is_implicit_lifetime_v<CommittedRange>);
static_assert(!std::is_default_constructible_v<ReservedRange>);
static_assert(!std::is_default_constructible_v<CommittedRange>);
static_assert(!std::is_constructible_v<ReservedRange, std::uintptr_t, std::size_t, std::size_t>);
static_assert(!std::is_constructible_v<CommittedRange, std::uintptr_t, std::size_t, std::size_t>);

// A byte count and a cap are no numbers.
static_assert(!std::is_convertible_v<std::size_t, ByteCount>);
static_assert(!std::is_convertible_v<std::size_t, ReserveCap>);

// A placement of an empty set is the unknown placement, and each kind keeps
// its node or its set.
consteval NumaNodeSet set_of_node_one() {
    NumaNodeSet nodes{};
    nodes.set(NumaNodeId::constant<1>());
    return nodes;
}
static_assert(Placement::interleaved(NumaNodeSet{}) == Placement::unknown());
static_assert(Placement::unknown().kind() == PlacementKind::unknown);
static_assert(Placement::on_node(NumaNodeId::constant<5>()).kind() == PlacementKind::node);
static_assert(Placement::on_node(NumaNodeId::constant<5>()).node() == NumaNodeId::constant<5>());
static_assert(Placement::on_node(NumaNodeId::constant<5>()) != Placement::on_node(NumaNodeId::constant<6>()));
static_assert(Placement::interleaved(set_of_node_one()).kind() == PlacementKind::interleaved);
static_assert(Placement::interleaved(set_of_node_one()).nodes() == set_of_node_one());
static_assert(Placement{} == Placement::unknown());
static_assert(Placement::first_touch().kind() == PlacementKind::first_touch);
static_assert(Placement::first_touch() != Placement::unknown() && Placement::first_touch().nodes().is_empty());

// Only the turn of a refused take makes the key of a sleep, and the key costs no byte.
static_assert(!std::is_default_constructible_v<RefusalSleepKey> && std::is_empty_v<RefusalSleepKey>);

// A refusal of the call for many ranges holds for the process only when the call itself is
// the cause.  Each other error can come from the state of one moment.
static_assert(reach_of_ranges_refusal(Errno::enosys) == RefusalReach::each_call);
static_assert(reach_of_ranges_refusal(Errno::eperm) == RefusalReach::each_call);
static_assert(reach_of_ranges_refusal(Errno::ebadf) == RefusalReach::each_call);
static_assert(reach_of_ranges_refusal(Errno::einval) == RefusalReach::each_call);
static_assert(reach_of_ranges_refusal(Errno::enomem) == RefusalReach::one_call);
static_assert(reach_of_ranges_refusal(Errno::eagain) == RefusalReach::one_call);
static_assert(reach_of_ranges_refusal(Errno::eintr) == RefusalReach::one_call);

// The floor of a booking holds only proofs that a mint made: no constructor
// of it takes no proof, and it holds from Linux 6.10, where both rows hold.
static_assert(!std::is_default_constructible_v<BookingFloor>);
static_assert(std::is_nothrow_copy_constructible_v<BookingFloor>);
static_assert(booking_floor_of(KernelVersion{6, 10, 0}).is_some());
static_assert(booking_floor_of(KernelVersion{6, 9, 12}).is_none());

}  // namespace foundation::os
