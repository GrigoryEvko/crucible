// A function returns the reference that a borrow match gives into the payload
// of its own local Option.
//
// A borrow match of a named sum can give a reference into its payload, by
// design (the annotation borrow_match of foundation/Linear.h).  The borrow
// check of the plugin tracks that reference as a borrow of the sum.
//
// Violation: the local Option ends at the return, so the reference names an
// object that ended.
//
// Expected diagnostic: the borrow check of the plugin refuses the return of a
// borrow of a local.  main calls the function and reads nothing through the
// reference, so no optimizer warning of GCC refuses the unit at -O3: the
// plugin error is the one reason at each level of optimization.

#include <foundation/core/Choice.h>

namespace {
inline constexpr int fallback = 0;

[[nodiscard]] int const& lend_from_a_local() noexcept {
    ::foundation::core::Option<int> const local = ::foundation::core::Option<int>::some(5);
    return local.match([](int const& value) noexcept -> int const& { return value; },
                       [] noexcept -> int const& { return fallback; });
}
}  // namespace

int main() {
    static_cast<void>(lend_from_a_local());
    return 0;
}
