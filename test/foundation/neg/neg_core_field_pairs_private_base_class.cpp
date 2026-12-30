// Negative compile test.  This file must fail to compile.
//
// No pair reads a field through a private base class.  A walk that leaves the base out
// would lose its fields in silence, so the class takes no pair.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {};

struct Node {
    std::uint64_t hash = 0;
};

struct Op : private Node {
    std::uint32_t kernel = 0;
};

struct OpImage {
    std::uint32_t kernel = 0;
};

int main() {
    Op const op{};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).kernel);
}
