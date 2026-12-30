// Negative compile test.  This file must fail to compile.
//
// The mark local_part keeps a field out of the pairs.  The source has a value for the
// marked field of the target, so the mark would lose this value.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {};

struct Op {
    std::uint32_t kernel = 0;
    bool is_view = false;
};

struct OpImage {
    std::uint32_t kernel = 0;
    [[= ::foundation::core::local_part{}]] bool is_view = false;
};

int main() {
    Op const op{.kernel = 3, .is_view = true};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).kernel);
}
