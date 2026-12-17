// safe_add_all checks each partial sum, not only the last one.  Here the
// first two terms already wrap std::uint32_t, and the third term is small.

#include <foundation/core/Checked.h>
#include <foundation/core/Number.h>

#include <cstdint>

inline constexpr std::uint32_t kHalf = ::foundation::core::max_of<std::uint32_t> / 2 + 1;
inline constexpr std::uint32_t kTotal = ::foundation::core::safe_add_all<std::uint32_t, kHalf, kHalf, 100u>;

int main() { return static_cast<int>(kTotal & 1u); }
