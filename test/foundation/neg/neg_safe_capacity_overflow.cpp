// safe_capacity is the product of a count and an element size, and
// safe_mul does the multiplication.  A product that std::size_t cannot hold
// stops the build, and it does not size a buffer too small.

#include <foundation/core/Checked.h>
#include <foundation/core/Number.h>

#include <cstddef>

inline constexpr std::size_t kCapacity = ::foundation::core::safe_capacity<::foundation::core::max_of<std::size_t>, 2u>;

int main() { return static_cast<int>(kCapacity & 1u); }
