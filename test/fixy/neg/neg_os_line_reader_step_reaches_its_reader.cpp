// Negative compile test.  This file must fail to compile.
//
// The reader calls its step in the middle of a read.  A step that reaches the
// reader can start a second read there, and that read moves the bytes of the
// first one.  The reach twin of with_next_line_from_ refuses the step with
// its reason at the call (ReachesNoLineReader of fixy/os/Stdio.h).

#include <fixy/Core.h>
#include <fixy/os/Stdio.h>
#include <foundation/os/Errno.h>

#include <cstddef>

int main() {
    ::fixy::os::LineReader<8> reader;
    static_cast<void>(reader.with_next_line_from_(
        [&reader](::fixy::View<char>) noexcept {
            static_cast<void>(reader.with_next_line_from_(
                [](::fixy::View<char>) noexcept {
                    return ::fixy::Result<std::size_t, ::foundation::os::Errno>{std::size_t{0}};
                },
                [](::fixy::TextView) noexcept {}));
            return ::fixy::Result<std::size_t, ::foundation::os::Errno>{std::size_t{0}};
        },
        [](::fixy::TextView) noexcept {}));
    return 0;
}
