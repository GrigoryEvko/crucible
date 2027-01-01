// Negative-compile test.  This file must fail to compile.
//
// The channel of a shape of the code states two rights in its list, and its function gives them in a
// different order.  The scope tests a body against the stated list, so a body could get a right that
// no test saw (the object of a scope of fixy/concurrent/SlotScope.h).
//
// Expected diagnostic: the assertion of the scope door, whose text names the two lists.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/effects/Ctx.h>

namespace {

// A right that moves and does not copy.  Role tells the two rights apart.
template <int Role>
class Right final {
public:
    Right() noexcept = default;
    Right(Right const&) = delete("a right has one holder");
    Right& operator=(Right const&) = delete("a right has one holder");
    Right(Right&&) noexcept = default;
    Right& operator=(Right&&) noexcept = default;
    ~Right() = default;
};
using Reader = Right<0>;
using Writer = Right<1>;
struct Counts final {};
struct Lanes final {
    ::foundation::effects::Alloc alloc;
    Counts counts;
};

template <class Brand>
class TwoRights final {
public:
    using brand_type = Brand;
    using ConsumerEnd = Reader;
    using Producers = Writer;
    using Rights = ::fixy::Record<Reader, Writer>;
    static constexpr bool has_pool = false;
    // The facts that the mint asks for (foundation/alloc/PlaceFacts.h).
    using value_type = int;
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{.places = ::fixy::ElementCount{1U},
                                               .when_full = ::foundation::alloc::FullAnswer::waits};
    }

    template <class Key>
    TwoRights(Key const& /*key*/, Lanes const& /*lanes*/) noexcept {}
    template <class Key>
    [[nodiscard]] ::fixy::Record<Writer, Reader> rights_of_each_slot(Key const& /*key*/) noexcept {
        return ::fixy::Record<Writer, Reader>{Writer{}, Reader{}};
    }
    [[nodiscard]] bool has_each_side_ended() const noexcept { return true; }
};

struct WrongShape final {
    using item_type = int;
    using producer_count = Counts;
    using lanes_of_mint = Lanes;
    template <class Brand>
    using channel = TwoRights<Brand>;
};

}  // namespace

int main() {
    static_cast<void>(::fixy::concurrent::mint_merge<WrongShape>(::foundation::effects::testing::test().alloc, Counts{},
                                                                 [](auto&, auto, auto) noexcept {}));
    return 0;
}
