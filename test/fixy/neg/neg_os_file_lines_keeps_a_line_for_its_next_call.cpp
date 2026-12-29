// The visitor of the lines of a file is an rvalue that holds a TextView by value, and its
// call is not const.  The read calls it for each line, so a call can store a line in the
// visitor, and the next call reads it after the line reader wrote its buffer again.
// for_each_file_line refuses it (FileLineVisitor of fixy/os/FileLines.h).

#include <fixy/os/FileLines.h>

#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>

int main() {
    ::foundation::effects::Test const test = ::foundation::effects::testing::test();
    auto const read = ::fixy::os::for_each_file_line<256>(
        test.io, test.block, "/proc/self/status",
        [kept = ::foundation::core::TextView{}](::foundation::core::TextView line) mutable noexcept {
            static_cast<void>(line);
            kept = ::foundation::core::TextView{};
            return ::foundation::os::Visit::proceed;
        });
    return static_cast<int>(read.is_ok());
}
