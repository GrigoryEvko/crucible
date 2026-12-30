// Negative compile test.  This file must fail to compile.
//
// The walk of the pairs reads the own fields of a class.  A field of a base class would
// stay unread in silence, so a class with a base takes no pair.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {};

struct Node {
    std::uint64_t hash = 0;
};

struct Op : Node {
    std::uint32_t kernel = 0;
};

struct OpImage {
    std::uint32_t kernel = 0;
};

int main() {
    Op const op{};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).kernel);
}
