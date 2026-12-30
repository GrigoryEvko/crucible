// Negative compile test.  This file must fail to compile.
//
// A pair moves values.  A View is a borrow, so its copy into a target could outlive the
// elements that it reads.

#include <foundation/core/FieldPairs.h>
#include <foundation/core/Region.h>

#include <cstdint>

struct Rule {};

struct Op {
    ::foundation::core::View<std::uint32_t const> inputs{};
};

struct OpImage {
    ::foundation::core::View<std::uint32_t const> inputs{};
};

int main() {
    Op const op{};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).inputs.size());
}
