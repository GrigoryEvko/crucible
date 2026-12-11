// mint_heap_columns takes the type of each column from the element that its
// init gives.  An init that gives a reference gives no element that a column
// can own: the mint would copy from an object of its caller.  The mint
// refuses it, and an init gives its element by value.

#include <cstddef>
#include <cstdint>

#include <foundation/core/Columns.h>
#include <foundation/effects/Effect.h>

int main() {
    std::uint64_t const base = 7;
    auto columns = ::foundation::core::mint_heap_columns(
        ::foundation::effects::testing::test().alloc, ::foundation::core::ElementCount{4},
        [&base](std::size_t /*position*/) noexcept -> std::uint64_t const& { return base; });
    return static_cast<int>(columns.size());
}
