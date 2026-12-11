// An init of mint_heap_columns is a mutable closure that keeps a cursor from
// call to call.  The mint builds the columns one after the other, so such
// state would follow the order of the columns and not of the rows.  The mint
// calls each init as a const object, and it refuses an init with no const
// call.

#include <foundation/core/Columns.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

int main() {
    auto columns = ::foundation::core::mint_heap_columns(
        ::foundation::effects::testing::test().alloc, ::foundation::core::ElementCount{4},
        [cursor = std::uint64_t{0}](std::size_t /*position*/) mutable noexcept { return cursor++; },
        [](std::size_t position) noexcept { return static_cast<std::uint32_t>(position); });
    return static_cast<int>(columns.size());
}
