// Negative compile test.  This file must fail to compile.
//
// The two fields of the pair have two types, and the rule converts none into the other.
// The pair takes no conversion of the language, which could cut the value.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {};

struct Op {
    std::uint32_t kernel = 0;
};

struct OpImage {
    std::uint8_t kernel = 0;
};

int main() {
    Op const op{.kernel = 300};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).kernel);
}
