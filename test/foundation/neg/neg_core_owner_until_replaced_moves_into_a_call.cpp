// An array with the word UntilReplaced ends with its holder, or when a new array
// comes in.  A call that takes an array by value would take the block out of the
// holder, so it does not compile.

#include <foundation/core/Array.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

namespace core = ::foundation::core;

struct Holder {
    core::HeapArray<int, core::UntilReplaced> part;
};

[[nodiscard, maybe_unused]] static std::size_t count_of(core::HeapArray<int> array) noexcept { return array.size(); }

int main() {
    Holder holder{
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<2>(), 1)};
    return static_cast<int>(count_of(std::move(holder.part)));
}
