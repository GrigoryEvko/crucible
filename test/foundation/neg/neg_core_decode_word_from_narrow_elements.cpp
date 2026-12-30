// A decode of two narrow integers to a word can wait for the store of each one.

#include <foundation/core/Array.h>
#include <foundation/core/Scalar.h>

namespace core = ::foundation::core;

int main() {
    core::FixedArray<std::uint32_t, 2> const halves{};
    static_cast<void>(core::decode<std::uint64_t>(halves));
    return 0;
}
