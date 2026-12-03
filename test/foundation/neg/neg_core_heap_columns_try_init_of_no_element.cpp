// try_mint_heap_columns takes the type of each column from the element that
// its init gives, as mint_heap_columns does.  An init that gives a reference
// gives no element that a column can own, and it fails the gate.

#include <cstddef>
#include <cstdint>

#include <foundation/core/Columns.h>
#include <foundation/effects/Effect.h>

int main() {
    std::uint64_t const base = 7;
    auto taken = ::foundation::core::try_mint_heap_columns(
        ::foundation::effects::testing::test().alloc, ::foundation::core::ElementCount{4},
        [&base](std::size_t /*position*/) noexcept -> std::uint64_t const& { return base; });
    return taken.is_ok() ? 0 : 1;
}
