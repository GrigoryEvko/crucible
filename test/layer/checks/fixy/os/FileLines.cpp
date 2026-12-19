// The compile-time checks of fixy/os/FileLines.h.

#include <fixy/os/FileLines.h>

#include <foundation/core/Text.h>
#include <foundation/os/Directory.h>

namespace fixy::os {

// A visitor takes each line by value with no throw and answers Visit.  A
// visitor that answers no Visit is no visitor.
static_assert(FileLineVisitor<
              decltype([](::foundation::core::TextView) noexcept { return ::foundation::os::Visit::proceed; }), 64>);
static_assert(!FileLineVisitor<decltype([](::foundation::core::TextView) noexcept {}), 64>);

// Two errors compare by their step and their Errno.
static_assert(FileLinesError{.step = FileLinesStep::open, .error = ::foundation::os::Errno::enoent}
              != FileLinesError{.step = FileLinesStep::read, .error = ::foundation::os::Errno::enoent});

}  // namespace fixy::os
