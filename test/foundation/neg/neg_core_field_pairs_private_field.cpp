// Negative compile test.  This file must fail to compile.
//
// A class keeps a claim in a private field, so no pair reads one.  The field needs the
// mark that keeps it out, or its value would be lost in silence.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Rule {};

class Op {
    std::uint32_t runs_ = 0;

public:
    std::uint32_t kernel = 0;

    [[nodiscard]] std::uint32_t runs() const noexcept { return runs_; }
};

struct OpImage {
    std::uint32_t kernel = 0;
};

int main() {
    Op const op{};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).kernel + op.runs());
}
