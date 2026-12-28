// Negative compile test.  This file must fail to compile.
//
// The function tests the result of a pin and lets it end.  The pin then stays, and the
// prior mask is gone with no decision of the caller.  A prior mask is linear: restore()
// gives the thread its mask back, and keep() lets the pin stay (PriorAffinity of
// fixy/os/Sched.h).

#include <fixy/os/Sched.h>
#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>

namespace {
[[nodiscard]] bool
is_pinned(::foundation::core::Result<::fixy::sched::PriorAffinity, ::foundation::os::Errno> pinned) noexcept {
    return pinned.is_ok();
}
}  // namespace

int main() {
    static_cast<void>(&is_pinned);
    return 0;
}
