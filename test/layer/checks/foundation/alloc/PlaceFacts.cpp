// The compile-time checks of foundation/alloc/PlaceFacts.h.

#include <foundation/alloc/PlaceFacts.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

namespace place_facts_check {

constexpr core::ElementCount count_of(std::size_t count) noexcept { return core::ElementCount{count}; }

// A part whose start gives its content back.
struct Refusing {
    using value_type = int;
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = count_of(64), .order = EndOrder::first_in_first_out};
    }
};
// A part whose start loses its content, and which counts the loss.
struct Counting {
    using value_type = int;
    std::uint64_t lost = 0;
    [[nodiscard]] std::uint64_t drops() const noexcept { return lost; }
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = count_of(64), .when_full = FullAnswer::ends_oldest};
    }
};
// A part that waits loses nothing, so it names no loss.
struct Waiting {
    using value_type = int;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = count_of(1), .when_full = FullAnswer::waits, .held_by_ender = count_of(1)};
    }
};
// The four wrong statements: no bound, a loss with no name, a side that holds more than the
// part, and no content.
struct Unbounded {
    using value_type = int;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.when_full = FullAnswer::waits};
    }
};
struct Silent {
    using value_type = int;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept { return PlaceFacts{.places = count_of(64)}; }
};
// A side that holds back more contents than the part has.
struct Hoarding {
    using value_type = int;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = count_of(4), .when_full = FullAnswer::waits, .held_by_starter = count_of(5)};
    }
};
struct HoardingAtTheEnd {
    using value_type = int;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = count_of(4), .when_full = FullAnswer::waits, .held_by_ender = count_of(5)};
    }
};
// A part and a cell whose start ends the oldest content, and waits for nothing.
struct EndsOldest {
    using value_type = int;
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = count_of(6), .when_full = FullAnswer::ends_oldest};
    }
};
struct KeepsTwo {
    static constexpr std::size_t kept_contents = 2;
};
// A channel with no facts of its type, which states its sure room alone.
struct StatesRoomAlone {
    static constexpr std::size_t sure_room = 2;
};
// A part whose starting thread misses so many of its four places.
template <std::size_t Missed>
struct Missing {
    using value_type = int;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = count_of(4), .when_full = FullAnswer::waits, .missed_by_starter = count_of(Missed)};
    }
};
struct Nameless {
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = count_of(4), .when_full = FullAnswer::waits};
    }
};
// A part whose contents each thread of a side reads, and one whose contents each thread starts, which
// says nothing.
template <SideCount Starters, SideCount Enders>
struct Sided {
    using value_type = int;
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{
            .places = count_of(4), .starters = Starters, .enders = Enders, .when_full = FullAnswer::waits};
    }
};
// A part whose mint takes its size, and owners that state a largest size or none.
struct Sized {
    using value_type = int;
    enum class place_size : std::uint8_t {
    };
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    [[nodiscard]] static constexpr PlaceFacts place_facts_of(place_size size) noexcept {
        return PlaceFacts{.places = count_of(static_cast<std::size_t>(size))};
    }
};
// The same for a size that is a quantity of 32 bits, as the one of a slot map, and for a bare number.
template <class Size>
struct SizedBy {
    using value_type = int;
    using place_size = Size;
    static constexpr NoLoss no_loss = NoLoss::starter_keeps_content;
    [[nodiscard]] static constexpr PlaceFacts place_facts_of(Size const& /*size*/) noexcept {
        return PlaceFacts{.places = count_of(4)};
    }
};
using SizedByQuantity = SizedBy<core::Quantity<core::unit::Element, std::uint32_t>>;
template <std::size_t Rows>
struct OwnerOfSized {
    static constexpr core::ElementCount most_rows{Rows};
};
template <class Part, class Owner>
concept FitsWithin = requires { typename PartWithin<Part, Owner>; };

}  // namespace place_facts_check

using namespace place_facts_check;

static_assert(StatesPlaces<Refusing> && StatesPlaces<Counting> && StatesPlaces<Waiting>);
static_assert(!StatesPlaces<Unbounded> && !StatesPlaces<Silent> && !StatesPlaces<Hoarding> && !StatesPlaces<Nameless>);
static_assert(!StatesPlaces<HoardingAtTheEnd> && !StatesPlaces<int>);
static_assert(StatesPlaces<Sided<SideCount::one, SideCount::each>>
              && !StatesPlaces<Sided<SideCount::each, SideCount::one>>);
// The sure room is the places without the missed ones, and a part with none is no part.  A proof of a
// wait counts it, and for a type with no facts it counts the stated capacity.
static_assert(StatesPlaces<Missing<3>> && !StatesPlaces<Missing<4>> && !StatesPlaces<Missing<5>>);
static_assert(sure_room_or<Missing<3>>(4) == 1 && sure_room_or<Missing<0>>(4) == 4 && sure_room_or<int>(4) == 4);
static_assert(StatesSureRoom<StatesRoomAlone> && StatesSureRoom<Missing<3>> && !StatesSureRoom<int>);
static_assert(!StatesPlaces<StatesRoomAlone> && sure_room_or<StatesRoomAlone>(4) == 2);
// A start that ends the oldest content has no sure room, and a proof reads the contents that stay.
static_assert(StatesKeptContents<EndsOldest> && StatesKeptContents<KeepsTwo> && !StatesKeptContents<StatesRoomAlone>
              && !StatesKeptContents<Missing<3>> && !StatesKeptContents<int>);
static_assert(StatesPlaces<EndsOldest> && !StatesSureRoom<EndsOldest> && !StatesSureRoom<KeepsTwo>);
static_assert(kept_contents_of<EndsOldest>() == 6 && kept_contents_of<KeepsTwo>() == 2
              && sure_room_or<KeepsTwo>(4) == 4);

// A part with a size of its mint has facts for each size, and no facts of its type alone.  In an owner
// that states the largest size, it is a part with a bound.  An owner with no size, or with the size
// zero, gives none.
static_assert(StatesPlacesOfSize<Sized> && !StatesPlaces<Sized> && !StatesPlacesOfSize<Refusing>);
static_assert(StatesPlaces<PartWithin<Sized, OwnerOfSized<12>>>
              && PartWithin<Sized, OwnerOfSized<12>>::place_facts() == Sized::place_facts_of(Sized::place_size{12}));
static_assert(FitsWithin<Sized, OwnerOfSized<1>> && !FitsWithin<Sized, OwnerOfSized<0>> && !FitsWithin<Sized, int>);
static_assert(!FitsWithin<Refusing, OwnerOfSized<12>>);
// An owner whose most rows pass the number of the size gives none.  The cast would give a size of 4, and
// a bound that is too small.
constexpr std::size_t kPast32Bits = (std::size_t{1} << 32) + 4;
static_assert(FitsWithin<SizedByQuantity, OwnerOfSized<kPast32Bits - 5>>
              && !FitsWithin<SizedByQuantity, OwnerOfSized<kPast32Bits>>);
static_assert(FitsWithin<Sized, OwnerOfSized<255>> && !FitsWithin<Sized, OwnerOfSized<256 + 4>>);
static_assert(!StatesPlacesOfSize<SizedBy<std::uint32_t>> && !FitsWithin<SizedBy<std::uint32_t>, OwnerOfSized<12>>);

// The two kinds of a bound add apart, and the total has both.
constexpr MemoryBound kHeap{.heap = core::ByteCount{std::size_t{96}}};
constexpr MemoryBound kPages{.own_pages = core::ByteCount{std::size_t{4096}}};
static_assert((kHeap + kPages).total().raw() == 4192);
static_assert((kHeap + kPages).times(count_of(3))
              == MemoryBound{.heap = core::ByteCount{std::size_t{288}},
                             .own_pages = core::ByteCount{std::size_t{12288}}});
static_assert(kHeap.or_the_larger(kPages) == kHeap + kPages);
static_assert(kHeap.or_the_larger(kHeap) == kHeap);

}  // namespace foundation::alloc
