// Negative compile test.  This file must fail to compile.
//
// The target has the field is_view, and no source has a field of this name.  The
// field would keep its first value in each result, so the pair refuses it.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {};

struct Op {
    std::uint32_t kernel = 0;
};

struct OpImage {
    std::uint32_t kernel = 0;
    bool is_view = false;
};

int main() {
    Op const op{.kernel = 3};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).kernel);
}
