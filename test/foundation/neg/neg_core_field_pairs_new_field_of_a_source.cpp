// Negative compile test.  This file must fail to compile.
//
// The source has the field is_view, and the target has no field of this name.  A
// conversion by hand would lose the value in silence, so the pair refuses the field.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {};

struct Op {
    std::uint32_t kernel = 0;
    bool is_view = false;
};

struct OpImage {
    std::uint32_t kernel = 0;
};

int main() {
    Op const op{.kernel = 3, .is_view = true};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).kernel);
}
