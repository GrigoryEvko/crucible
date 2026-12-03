// An init of try_mint_heap_columns captures a linear end by move.  The mint
// calls the init for each position, and a call is no consume, so the end
// would end with the init.  The try mint refuses an init that holds a linear
// value, as the plain mint does.

#include <foundation/Linear.h>
#include <foundation/core/Columns.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] End {
    int handle = 0;
    constexpr explicit End(int value) noexcept : handle{value} {}
    constexpr End(End&&) noexcept = default;
    constexpr End& operator=(End&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    End(End const&) = delete("a linear end of the fixture does not copy");
    End& operator=(End const&) = delete("a linear end of the fixture does not copy");
};
}  // namespace

int main() {
    End end{1};
    auto taken = ::foundation::core::try_mint_heap_columns(
        ::foundation::effects::testing::test().alloc, ::foundation::core::ElementCount{4},
        [held = std::move(end)](std::size_t position) noexcept {
            return std::uint64_t{position + static_cast<std::size_t>(held.handle)};
        });
    return taken.is_ok() ? 0 : 1;
}
