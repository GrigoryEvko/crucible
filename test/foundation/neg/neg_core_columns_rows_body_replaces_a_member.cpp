// A body of the rows that reaches a writer of the columns of a member could give them
// new storage under the rows, as it could for the columns of a function.

#include <foundation/core/Columns.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace core = ::foundation::core;

struct Holder {
    core::HeapColumnsOf<core::UntilReplaced, int> part{};
};

[[nodiscard]] static core::HeapColumns<int> mint_rows() noexcept {
    return core::mint_heap_columns(::foundation::effects::testing::test().alloc, core::ElementCount{2},
                                   [](std::size_t row) noexcept { return static_cast<int>(row); });
}

int main() {
    Holder holder{};
    holder.part = mint_rows();
    core::with_rows(holder.part.view(), [&holder](auto rows) noexcept {
        holder.part = mint_rows();
        return rows.size();
    });
    return 0;
}
