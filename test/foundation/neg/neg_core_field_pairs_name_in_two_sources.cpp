// Negative compile test.  This file must fail to compile.
//
// Two sources have a field of one name, so no rule tells which value the target takes.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {};

struct Op {
    std::uint32_t kernel = 0;
};

struct OpImage {
    std::uint32_t kernel = 0;
};

int main() {
    Op const first{.kernel = 3};
    OpImage const second{.kernel = 4};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(first, second).kernel);
}
