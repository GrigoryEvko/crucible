// Negative compile test.  This file must fail to compile.
//
// The contents of the part are Boxes, and the caller names no hand.  A side that took a Box out has its
// memory in hand, and no place counts it.  A number with no word about the hands would be too small, so
// bound_part asks for the hand of each side.

#include <foundation/alloc/Demand.h>
#include <foundation/core/Ref.h>

#include <cstddef>

namespace {
struct Shelf final {
    using value_type = ::foundation::core::Box<int>;
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{.places = ::foundation::core::ElementCount{std::size_t{8}}};
    }
};
}  // namespace

int main() {
    constexpr ::foundation::alloc::PartBound bound = ::foundation::alloc::bound_part<Shelf>();
    return bound.contents.raw() == 0 ? 0 : 1;
}
