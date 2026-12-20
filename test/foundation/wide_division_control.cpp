// The control of the import check of the division of 128 bits
// (check_no_wide_division.cmake): a division of unsigned __int128 by a value
// of run time imports __udivti3 of libgcc, so the check can see an import.

#include <cstdint>

namespace {

__extension__ using Wide = unsigned __int128;

// The quotient of a dividend of 128 bits by a divisor, through the division
// of the compiler, which calls __udivti3.
[[gnu::used, gnu::noinline]] std::uint64_t divide_through_the_library(Wide dividend, std::uint64_t divisor) noexcept {
    return static_cast<std::uint64_t>((dividend / divisor) & ~std::uint64_t{0});
}

}  // namespace
