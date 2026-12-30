// Negative compile test.  This file must fail to compile.
//
// The rule takes a Shape.  A StridedShape converts to its base class with no cast, so a
// call of the rule compiles, and the stride would be lost in silence.  The pair takes
// only a rule for the type of the field itself.

#include <foundation/core/FieldPairs.h>

#include <cstdint>
#include <type_traits>

struct Shape {
    std::uint32_t rows = 0;
};

struct StridedShape : Shape {
    std::uint32_t stride = 0;
};

struct Rule {
    [[nodiscard]] constexpr std::uint64_t operator()(Shape const& shape,
                                                     std::type_identity<std::uint64_t> /*to*/) const noexcept {
        return shape.rows;
    }
};

struct Op {
    StridedShape shape{};
};

struct OpImage {
    std::uint64_t shape = 0;
};

int main() {
    Op const op{};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).shape);
}
