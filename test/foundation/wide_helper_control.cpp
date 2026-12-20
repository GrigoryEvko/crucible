// The control of the import check of the helpers of 128 bits of libgcc
// (check_no_wide_helper.cmake).  Each function makes the compiler call one
// helper that the check refuses in an archive of the tree, so the check can
// see each of their imports.

#include <cstdint>

namespace {

__extension__ using Unsigned = unsigned __int128;
__extension__ using Signed = __int128;

// The quotient of an unsigned division, which calls __udivti3.
[[gnu::used, gnu::noinline]] Unsigned divide_unsigned(Unsigned dividend, Unsigned divisor) noexcept {
    return dividend / divisor;
}

// The remainder of an unsigned division, which calls __umodti3.
[[gnu::used, gnu::noinline]] Unsigned take_unsigned_remainder(Unsigned dividend, Unsigned divisor) noexcept {
    return dividend % divisor;
}

// The quotient of a signed division, which calls __divti3.
[[gnu::used, gnu::noinline]] Signed divide_signed(Signed dividend, Signed divisor) noexcept {
    return dividend / divisor;
}

// The remainder of a signed division, which calls __modti3.
[[gnu::used, gnu::noinline]] Signed take_signed_remainder(Signed dividend, Signed divisor) noexcept {
    return dividend % divisor;
}

// The conversion of an unsigned word to double, which calls __floatuntidf.
[[gnu::used, gnu::noinline]] double convert_unsigned(Unsigned value) noexcept { return static_cast<double>(value); }

// The conversion of a signed word to double, which calls __floattidf.
[[gnu::used, gnu::noinline]] double convert_signed(Signed value) noexcept { return static_cast<double>(value); }

}  // namespace
