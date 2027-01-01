// Negative compile test.  This file must fail to compile.
//
// The contents of the part are Boxes, and the caller names the hand of one side.  The other side can
// have a Box in hand too, and nobody would see that the number leaves it out.  So bound_part asks for
// the hand of each side, and a side that never has a Box gives EmptyHand.

#include <foundation/alloc/Demand.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <cstddef>

namespace {
using Content = ::foundation::core::Box<int>;
struct Shelf final {
    using value_type = Content;
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{.places = ::foundation::core::ElementCount{std::size_t{8}}};
    }
};
struct Hand final {
    ::foundation::core::Option<Content> taken;
};
}  // namespace

int main() {
    constexpr ::foundation::alloc::PartBound bound = ::foundation::alloc::bound_part<Shelf, Hand>();
    return bound.contents.raw() == 0 ? 0 : 1;
}
