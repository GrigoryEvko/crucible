// Negative compile test.  This file must fail to compile.
//
// The rule takes a byte.  An unscoped enumerator converts to an integer with no cast, so
// a call of the rule compiles, and the value 300 would arrive as 44.  The pair takes only
// a rule for the type of the field itself.

#include <foundation/core/FieldPairs.h>

#include <cstdint>
#include <type_traits>

struct Rule {
    [[nodiscard]] constexpr std::uint16_t operator()(std::uint8_t byte,
                                                     std::type_identity<std::uint16_t> /*to*/) const noexcept {
        return byte;
    }
};

enum Kernel : std::uint32_t {
    matmul = 300
};

struct Op {
    Kernel kernel = matmul;
};

struct OpImage {
    std::uint16_t kernel = 0;
};

int main() {
    Op const op{};
    return static_cast<int>(::foundation::core::gather_fields<OpImage, Rule>(op).kernel);
}
