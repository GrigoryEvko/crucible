// A body of a scope over the rows of heap columns takes the columns as an
// argument that writes, and gives them new storage.  The rows of the scope
// would then read the freed storage, so with_rows refuses an argument that is
// a writer of the columns, as it refuses such a capture.

#include <foundation/core/Columns.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

int main() {
    auto columns =
        ::foundation::core::mint_heap_columns(::foundation::effects::testing::test().alloc, 4,
                                              [](std::size_t position) noexcept { return std::uint64_t{position}; });
    std::size_t const count = ::foundation::core::with_rows(
        columns.view(),
        [](auto rows, ::foundation::core::HeapColumns<std::uint64_t>& held) noexcept {
            held = ::foundation::core::HeapColumns<std::uint64_t>{};
            return rows.size();
        },
        columns);
    return static_cast<int>(count);
}
