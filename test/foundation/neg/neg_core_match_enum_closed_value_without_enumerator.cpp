// Negative-compile test. This file must fail to compile.
//
// Strength is closed, so each of its values names an enumerator.  The first
// arm also names the value 9, which no enumerator names and no door gives,
// so the arm never runs for it, and the build refuses the match.
//
// Expected diagnostic: an arm of a closed enumeration names a value that no
// enumerator names.

#include <foundation/core/EnumMatch.h>

#include <cstdint>

enum class Strength : std::uint8_t {
    none,
    acquire,
    release,
    seq_cst
};

int main() {
    namespace core = ::foundation::core;
    return core::match_enum(Strength::none,
                            core::arm<Strength::none, Strength::acquire, Strength{9}>([] noexcept { return 0; }),
                            core::arm<Strength::release, Strength::seq_cst>([] noexcept { return 1; }));
}
