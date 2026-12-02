// mint_heap_columns takes the types of its columns from the parts of the
// Record that fill gives.  A fill that gives a plain value names no column,
// and it fails the gate.

#include <cstddef>

#include <foundation/core/Columns.h>
#include <foundation/effects/Effect.h>

int main() {
    auto columns = ::foundation::core::mint_heap_columns(::foundation::effects::testing::test().alloc, 4,
                                                         [](std::size_t position) noexcept { return position; });
    return static_cast<int>(columns.size());
}
