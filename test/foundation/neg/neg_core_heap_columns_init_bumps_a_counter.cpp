// Two inits of mint_heap_columns share one cursor, which each captures by a
// reference that is not const, as a decoder of rows does.  The mint calls the
// first init for each position and then the second init, so the second column
// would get the cursor after the whole first column: wrong rows, in silence.
// The mint refuses an init that reaches a place that it could write.

#include <foundation/core/Columns.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

int main() {
    std::uint64_t cursor = 0;
    auto columns = ::foundation::core::mint_heap_columns(
        ::foundation::effects::testing::test().alloc, ::foundation::core::ElementCount{4},
        [&cursor](std::size_t /*position*/) noexcept { return cursor++; },
        [&cursor](std::size_t /*position*/) noexcept { return static_cast<std::uint32_t>(cursor); });
    return static_cast<int>(columns.size());
}
