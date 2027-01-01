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
struct Nameless {
    [[nodiscard]] static consteval PlaceFacts place_facts() noexcept {
        return PlaceFacts{.places = count_of(4), .when_full = FullAnswer::waits};
    }
};

}  // namespace place_facts_check

using namespace place_facts_check;

static_assert(StatesPlaces<Refusing> && StatesPlaces<Counting> && StatesPlaces<Waiting>);
static_assert(!StatesPlaces<Unbounded> && !StatesPlaces<Silent> && !StatesPlaces<Hoarding> && !StatesPlaces<Nameless>);
static_assert(!StatesPlaces<HoardingAtTheEnd> && !StatesPlaces<int>);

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
