// A second read of a file into one text ends each view of the first content.
//
// Violation: the program compares a view of the first content with the second
// content.  The two name the same characters, so they are always equal.
//
// Expected diagnostic: the borrow check names the read of the view and the
// second call.

#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    ::foundation::core::FixedText<64> text{};
    static_cast<void>(::foundation::os::read_file(test.io, test.block, "/proc/loadavg", text));
    ::foundation::core::TextView const load = text.view();
    static_cast<void>(::foundation::os::read_file(test.io, test.block, "/proc/uptime", text));
    return ::foundation::core::equal(load, text.view()) ? 1 : 0;
}
