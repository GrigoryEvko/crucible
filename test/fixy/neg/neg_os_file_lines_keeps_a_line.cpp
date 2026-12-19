// The visitor of the lines of a file captures by reference an Option of a
// TextView, which the caller reads after the read.  The visitor can keep a
// line there, but the line borrows the buffer of the line reader and lives
// only in its call.  for_each_file_line refuses a visitor that can store a
// borrow outside the call (StoresNoBorrowOutside of
// foundation/core/CaptureStore.h).

#include <fixy/os/FileLines.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

int main() {
    ::foundation::effects::Test const test = ::foundation::effects::testing::test();
    ::foundation::core::Option<::foundation::core::TextView> kept{::foundation::core::none};
    auto visit = [&kept](::foundation::core::TextView line) noexcept {
        static_cast<void>(line);
        static_cast<void>(kept.is_some());
        return ::foundation::os::Visit::proceed;
    };
    auto const read = ::fixy::os::for_each_file_line<256>(test.io, test.block, "/proc/self/status", visit);
    return static_cast<int>(read.is_ok());
}
