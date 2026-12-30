// The free frame door takes an array and gives it back.  An array that ends with its
// holder does not move into the frame.

#include <foundation/core/Array.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace core = ::foundation::core;

struct Holder {
    core::HeapArray<int, core::UntilReplaced> part;
};

int main() {
    Holder holder{
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<2>(), 1)};
    core::with_mut(std::move(holder.part), [](auto run) noexcept { core::fill(run, 2); });
    return static_cast<int>(holder.part.size());
}
