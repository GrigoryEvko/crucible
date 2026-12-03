// The body of a scope over the rows of heap columns holds the columns by a
// reference that writes, and gives them new storage.  The rows of the scope
// would then read the freed storage, so with_rows refuses a body that reaches
// a writer of the columns.

#include <foundation/core/Columns.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

int main() {
    auto columns =
        ::foundation::core::mint_heap_columns(::foundation::effects::testing::test().alloc, 4,
                                              [](std::size_t position) noexcept { return std::uint64_t{position}; });
    std::size_t const count = ::foundation::core::with_rows(columns.view(), [&columns](auto rows) noexcept {
        columns = ::foundation::core::HeapColumns<std::uint64_t>{};
        return rows.size();
    });
    return static_cast<int>(count);
}
