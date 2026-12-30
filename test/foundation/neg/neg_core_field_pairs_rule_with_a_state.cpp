// Negative compile test.  This file must fail to compile.
//
// A rule is a class with no state: the door makes a new one for each field.  The state
// of this rule would be zero at each call.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {
    std::uint32_t offset = 0;
};

struct Op {
    std::uint32_t kernel = 0;
};

struct OpImage {
    std::uint32_t kernel = 0;
};

int main() {
    Op const op{.kernel = 3};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).kernel);
}
