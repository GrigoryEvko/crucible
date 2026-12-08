// Negative-compile test. This file must fail to compile.
//
// Errno is open, so an arm can name a number that no name gives.  The two
// arms below name the number 900, so only the first of them would run for
// it, and the build refuses the match.
//
// Expected diagnostic: the arms name one value with no enumerator two times.

#include <foundation/core/EnumMatch.h>
#include <foundation/os/Errno.h>

int main() {
    namespace core = ::foundation::core;
    using ::foundation::os::Errno;
    return core::match_enum(Errno::eintr, core::arm<Errno{900}>([] noexcept { return 0; }),
                            core::arm<Errno{900}, Errno::eintr>([] noexcept { return 1; }),
                            core::otherwise([](Errno) noexcept { return 2; }));
}
