// Negative compile test.  This file must fail to compile.
//
// A reader of lines calls its step many times with no consume, so a token
// that the step holds by value would end with the step after the call, where
// no rule reads it.  The linear twin of with_next_line_from_ refuses the step
// with its reason at the call (LinearBody of foundation/core/DoorGates.h).

#include <fixy/Core.h>
#include <fixy/os/Stdio.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Errno.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <utility>

namespace {
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    ::fixy::os::LineReader<8> reader;
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    static_cast<void>(reader.with_next_line_from_(
        [held = std::move(spent)](::fixy::View<char>) noexcept {
            return ::fixy::Result<std::size_t, ::foundation::os::Errno>{std::size_t{0}};
        },
        [](::fixy::TextView) noexcept {}));
    return 0;
}
