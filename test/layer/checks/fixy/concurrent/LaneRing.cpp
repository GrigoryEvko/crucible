// The compile-time checks of fixy/concurrent/LaneRing.h.

#include <fixy/concurrent/LaneRing.h>

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

namespace detail::lane_ring_checks {

struct LanesOwner final {};
using Ring = LaneRing<std::uint64_t, 4, LaneCount{2}, LanesOwner>;

// The ring states synchronized_by_proof{}, and the check of the mark holds on
// it: no door keeps a borrow that a caller gives it.
static_assert(::foundation::core::detail::synchronized_by_proof_check_v<Ring>);

// A linear element is no ring value: a ring copies the bytes of its slots and
// drops no slot, so it holds only a trivially copyable value, and no ring of
// lanes of a linear element exists.
struct[[= ::foundation::linear::linear{}]] LinearToken final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    LinearToken() noexcept = default;
    LinearToken(LinearToken&&) noexcept = default;
    LinearToken& operator=(LinearToken&&) noexcept { return *this; }
    LinearToken(LinearToken const&) = delete("a linear token has one owner");
};
static_assert(!RingValue<LinearToken>);
template <typename T>
concept NamesLaneRingOf = requires { typename LaneRing<T, 4, LaneCount{2}, LanesOwner>; };
static_assert(NamesLaneRingOf<std::uint64_t> && !NamesLaneRingOf<LinearToken>);

// The facts of the ring as a part that holds items.  A ring of one lane has one producer.
using ::foundation::alloc::PlaceFacts;
using ::foundation::alloc::SideCount;
using ::foundation::core::ElementCount;
template <LaneCount Lanes>
using WideRing = LaneRing<std::uint64_t, 64, Lanes, LanesOwner>;
static_assert(::foundation::alloc::StatesPlaces<Ring>);
static_assert(WideRing<LaneCount{3}>::place_facts()
              == PlaceFacts{.places = ElementCount{std::size_t{192}},
                            .starters = SideCount::many,
                            .order = ::foundation::alloc::EndOrder::first_in_first_out,
                            .held_by_ender = ElementCount{std::size_t{3 * 15}},
                            .missed_by_starter = ElementCount{std::size_t{2 * 64 + 15}}});
static_assert(WideRing<LaneCount{1}>::place_facts().starters == SideCount::one);
// A producer has its own lane, without the places that the consumer gives back later.  The channel
// around the ring and the parked form state the same room.
static_assert(WideRing<LaneCount{1}>::place_facts().sure_room().raw() == 64 - 15
              && WideRing<LaneCount{3}>::place_facts().sure_room().raw() == 64 - 15);
// In the smallest lanes, the consumer holds back no more than the ring has (StatesPlaces).
static_assert(::foundation::alloc::StatesPlaces<LaneRing<std::uint64_t, 1, LaneCount{1}, LanesOwner>>
              && ::foundation::alloc::StatesPlaces<LaneRing<std::uint64_t, 1, LaneCount{3}, LanesOwner>>);

}  // namespace detail::lane_ring_checks

}  // namespace fixy::concurrent
