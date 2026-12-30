// Columns with the word WithHolder take no new storage after their build, so an
// assignment of the columns of a function does not compile.

#include <foundation/core/Columns.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace core = ::foundation::core;

struct Holder {
    core::HeapColumnsOf<core::WithHolder, int> part;
};

[[nodiscard]] static core::HeapColumns<int> mint_rows() noexcept {
    return core::mint_heap_columns(::foundation::effects::testing::test().alloc, core::ElementCount{2},
                                   [](std::size_t row) noexcept { return static_cast<int>(row); });
}

int main() {
    Holder holder{mint_rows()};
    holder.part = mint_rows();
    return static_cast<int>(holder.part.size());
}
