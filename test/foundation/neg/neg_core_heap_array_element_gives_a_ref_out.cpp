// The element door with_element of a HeapArray refuses arms that give a Ref
// of the element that the door lends to write.
//
// Violation: on_some returns a Ref of the element.  Another name of the
// array could replace its storage, so the Ref would name freed storage.
//
// Expected diagnostic: BorrowsOnlyFromCalls of foundation/core/Choice.h refuses the
// result of the arms, which holds an address.  Thus the call finds no door
// with_element.

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {
struct NodeBrand final {};
struct Node {
    using brand_type = NodeBrand;
    ::foundation::core::Atomic<int> label{0};
};
using NodeRef = ::foundation::core::Ref<Node, NodeBrand>;
}  // namespace

int main() {
    ::foundation::core::HeapArray<Node> array = ::foundation::core::mint_heap_array_with<Node>(
        ::foundation::effects::testing::test().alloc, ::foundation::core::HeapCount<Node>::constant<4>(),
        [](std::size_t) noexcept { return Node{}; });
    auto const kept = array.with_element(
        0, [](Node& first) noexcept { return ::foundation::core::some(::foundation::core::to(first)); },
        [] noexcept { return ::foundation::core::Option<NodeRef>{::foundation::core::none}; });
    return kept.is_some() ? 0 : 1;
}
