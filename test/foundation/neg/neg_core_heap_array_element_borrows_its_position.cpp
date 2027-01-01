// The position that mint_heap_array_with gives to its init ends with the call.
//
// Violation: each element keeps a Ref of its position, which is an object of the door, so the
// array would hold borrows of a frame that ended.
//
// Expected diagnostic: the rule view-escape finds a borrow of an argument of the lent call in its
// result.

#include <foundation/core/Array.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {
namespace core = ::foundation::core;
using Kept = core::Option<core::Ref<std::size_t const>>;
}  // namespace

int main() {
    auto const kept = core::mint_heap_array_with<Kept>(
        ::foundation::effects::testing::test().alloc, core::HeapCount<Kept>::constant<4>(),
        [](std::size_t const& position) noexcept { return Kept::some(core::erase_brand(core::to(position))); });
    return static_cast<int>(kept.size());
}
