// Negative compile test.  This file must fail to compile.
//
// write_public_field writes a public field alone (foundation/core/FieldPairs.h).  A class can give
// the reflection of its private field to each reader, and the language makes no access check for
// a splice.  With no constraint, the door would then write the claim of the class.
//
// Expected diagnostic: the constraint PublicFieldOf does not hold.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

class Ticket {
    std::uint32_t uses_left_ = 1;

public:
    static constexpr std::meta::info claim = ^^uses_left_;

    [[nodiscard]] std::uint32_t uses_left() const noexcept { return uses_left_; }
};

int main() {
    Ticket ticket{};
    ::foundation::core::write_public_field<Ticket::claim>(ticket, 9);
    return static_cast<int>(ticket.uses_left());
}
