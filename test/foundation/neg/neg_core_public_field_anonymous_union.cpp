// Negative compile test.  This file must fail to compile.
//
// The doors of a public field take a field with a name (foundation/core/FieldPairs.h).  An anonymous
// union is a public field of its class with no name.  A read of it would copy the bytes of a member
// that can be inactive.
//
// Expected diagnostic: the constraint PublicFieldOf does not hold for a field with no identifier.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

struct Number {
    union {
        std::uint32_t whole = 0;
        float real;
    };
};

constexpr std::meta::info kUnion =
    std::meta::nonstatic_data_members_of(^^Number, std::meta::access_context::unprivileged())[0];

int main() {
    Number const number{};
    auto const copy = ::foundation::core::read_public_field<kUnion>(number);
    return sizeof(copy);
}
