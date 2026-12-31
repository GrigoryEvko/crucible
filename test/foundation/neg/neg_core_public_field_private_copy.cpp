// Negative compile test.  This file must fail to compile.
//
// read_public_field gives a copy of the value of a field (foundation/core/FieldPairs.h).  The type
// of this field keeps its copy private, so only its own doors give a copy.  A trivial copy that is
// private is still trivial, so the door asks for a public one by itself.
//
// Expected diagnostic: the copy constraint of the door does not hold.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

class Lanes {
    std::uint32_t word_ = 0;

    constexpr Lanes(Lanes const&) noexcept = default;
    constexpr Lanes& operator=(Lanes const&) noexcept = default;

public:
    constexpr Lanes() noexcept = default;
    [[nodiscard]] constexpr std::uint32_t word() const noexcept { return word_; }
};

struct Descriptor {
    Lanes sizes{};
};

int main() {
    Descriptor const descriptor{};
    return static_cast<int>(::foundation::core::read_public_field<^^Descriptor::sizes>(descriptor).word());
}
