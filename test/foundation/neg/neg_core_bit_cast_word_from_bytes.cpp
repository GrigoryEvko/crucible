// A bit_cast of an array of bytes to a word can wait for each store that filled the array.

#include <foundation/core/Array.h>
#include <foundation/core/Scalar.h>

namespace core = ::foundation::core;

int main() {
    core::FixedArray<std::byte, 8> const bytes{};
    static_cast<void>(core::bit_cast<std::uint64_t>(bytes));
    return 0;
}
