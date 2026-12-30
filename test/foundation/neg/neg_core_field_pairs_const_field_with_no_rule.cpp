// Negative compile test.  This file must fail to compile.
//
// The constructor of the target wrote its const field, so no pair writes it.  The rule
// has no call that compares the stored value with the field, and the value would be lost.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {};

struct Op {
    std::uint32_t const kind = 1;
    std::uint32_t kernel = 0;
};

struct OpImage {
    std::uint32_t kind = 2;
    std::uint32_t kernel = 0;
};

int main() {
    Op op{};
    return ::foundation::core::scatter_fields<Rule>(OpImage{}, op) ? 0 : 1;
}
