// The element door with_masked of a MaskedArray refuses a body that gives a
// Ref of the element that the door lends to write.
//
// Violation: the body returns a Ref of the element.  Another name of the
// array could replace its storage, so the Ref would name freed storage.
//
// Expected diagnostic: BorrowsOnlyFromCalls of foundation/core/Choice.h refuses the
// result, which holds an address.  Thus the call finds no door with_masked.

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace {
struct NodeBrand final {};
struct Node {
    using brand_type = NodeBrand;
    ::foundation::core::Atomic<int> label{0};
};
}  // namespace

int main() {
    ::foundation::core::MaskedArray<Node> array = ::foundation::core::mint_masked_array<Node>(
        ::foundation::effects::testing::test().alloc, ::foundation::core::MaskedCount::constant<4>());
    auto const kept = array.with_masked(0, [](Node& first) noexcept { return ::foundation::core::to(first); });
    return kept->label.load_relaxed();
}
