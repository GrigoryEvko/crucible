// Negative compile test.  This file must fail to compile.
//
// combine_fields gives each field of a class to its rule (foundation/core/FieldPairs.h).  A
// person adds the field host, and the rule knows no difference of two hosts.  A difference
// that names each field by hand would leave the host at its first value in silence.
//
// Expected diagnostic: the rule has no call for the type of the field host.

#include <foundation/core/FieldPairs.h>

#include <cstdint>

enum class Host : std::uint8_t {
    none = 0,
    first = 1
};

struct Reading {
    std::uint64_t waits = 0;
    Host host = Host::none;
};

struct Difference {
    [[nodiscard]] constexpr std::uint64_t operator()(std::uint64_t left, std::uint64_t right) const noexcept {
        return left - right;
    }
};

int main() {
    Reading const newer{};
    Reading const older{};
    return static_cast<int>(::foundation::core::combine_fields<Difference>(newer, older).waits);
}
