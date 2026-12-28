// mint_heap_columns_in_runs with runs of no row would never reach the count, so
// the mint takes a run of at least one row.

#include <cstddef>

#include <foundation/core/Columns.h>
#include <foundation/effects/Effect.h>

int main() {
    auto columns = ::foundation::core::mint_heap_columns_in_runs<0>(
        ::foundation::effects::testing::test().alloc, ::foundation::core::ElementCount{4},
        [](std::size_t /*end*/) noexcept {}, [](std::size_t position) noexcept { return position; });
    return static_cast<int>(columns.size());
}
