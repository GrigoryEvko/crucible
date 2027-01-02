// The compile-time checks of fixy/concurrent/BroadcastChannel.h.

#include <fixy/concurrent/BroadcastChannel.h>

#include <fixy/os/ThreadTasks.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Demand.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent::detail::broadcast_checks {

struct CheckBrand final {};
struct OtherBrand final {};
using Shape = BroadcastOf<std::uint64_t, LaneCells{64}, LaneCount{8}>;
using CheckChannel = Shape::channel<CheckBrand>;
using Producer = CheckChannel::ProducerEnd;
using Consumer = CheckChannel::ConsumerEnd;

// Each end is linear and owes a consume, the drop door does not end it, and a thread can own
// it (the ends).  Only an end that the caller gives up closes, and it gives its proof.
template <class End>
concept Closes = requires(End end) {
    { static_cast<End>(end).close() } -> std::same_as<::foundation::EndProof<std::remove_cvref_t<End>>>;
};
template <class End>
inline constexpr bool ends_only_at_its_close =
    ::foundation::linear::is_linear_v<End> && ::foundation::linear::owes_consume_at_end(^^End)
    && !::foundation::linear::DroppableLinear<End> && ::fixy::thread::ThreadRight<End> && !Closes<End&> && Closes<End&&>
    && !std::is_copy_constructible_v<End> && !std::is_move_assignable_v<End>;
static_assert(ends_only_at_its_close<Producer> && ends_only_at_its_close<Consumer>);

// An end has its channel and its position, and a producer has its channel a second time for a push (the
// guard of an end).
static_assert(sizeof(Producer) == 40 && sizeof(Consumer) == 24);

// The ends of two channels have two types, and so have their positions.  So no position fits
// the ring of another channel.
using OtherChannel = Shape::channel<OtherBrand>;
static_assert(!std::is_constructible_v<Consumer, OtherChannel::ConsumerEnd>);
static_assert(!std::same_as<CheckChannel::consumer_position, OtherChannel::consumer_position>);
static_assert(!std::is_constructible_v<CheckChannel::consumer_position, OtherChannel::consumer_position>);
static_assert(!std::is_constructible_v<CheckChannel::producer_position, OtherChannel::producer_position>);

// Only the scope mint builds a channel.  Two threads can write it, because each door of it
// that writes takes the key of an end.
static_assert(!std::is_default_constructible_v<CheckChannel> && !std::is_move_constructible_v<CheckChannel>);
static_assert(::foundation::transfer::Synchronized<CheckChannel>);

// The bound of a shape is the bound of the list of its consumers.  A larger bound adds nothing
// to the channel, and the channel adds nothing to its ring.
template <std::size_t Most>
concept HasAShape = requires { typename BroadcastOf<std::uint64_t, LaneCells{64}, LaneCount{Most}>; };
static_assert(HasAShape<1> && HasAShape<1024> && !HasAShape<1025> && !HasAShape<0>);
static_assert(sizeof(CheckChannel)
              == sizeof(BroadcastOf<std::uint64_t, LaneCells{64}, LaneCount{1024}>::channel<CheckBrand>));
static_assert(sizeof(CheckChannel) == 64 + 64 + 64 * sizeof(std::uint64_t) + 64);

// The facts of the channel are those of its ring, and its one block has a line for each consumer that
// the mint can open.
static_assert(::foundation::alloc::StatesPlaces<CheckChannel> && CheckChannel::place_facts().places.raw() == 64
              && CheckChannel::place_facts().enders == ::foundation::alloc::SideCount::each);
static_assert(::foundation::alloc::bound_part<CheckChannel>().contents.raw() == 64);
static_assert(::foundation::alloc::bound_part<CheckChannel>().memory
              == ::foundation::alloc::MemoryBound{
                  .heap = ::foundation::alloc::block_bytes(::foundation::core::ByteCount{std::size_t{8 * 64}})});

// An item is Shareable and holds no address (the items).
struct Borrower final {
    ::foundation::core::View<int const> text{};
};
static_assert(BroadcastValue<std::uint64_t> && !BroadcastValue<::foundation::core::Box<int>>);
static_assert(!BroadcastValue<::foundation::core::Atomic<int>> && !BroadcastValue<Borrower>);

}  // namespace fixy::concurrent::detail::broadcast_checks
