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

// The read calls its visitor for each line.  So a visitor that can keep a line in a View
// of its own for its next call is no visitor.  One that counts its calls, and one that
// only reads its View, are visitors.
template <class Held>
struct ChangingVisitor {
    Held held{};
    ::foundation::os::Visit operator()(::foundation::core::TextView) noexcept {
        held = Held{};
        return ::foundation::os::Visit::proceed;
    }
};
struct ReadingVisitor {
    ::foundation::core::TextView wanted{};
    ::foundation::os::Visit operator()(::foundation::core::TextView line) const noexcept {
        return line.size() == wanted.size() ? ::foundation::os::Visit::stop : ::foundation::os::Visit::proceed;
    }
};
static_assert(!FileLineVisitor<ChangingVisitor<::foundation::core::TextView>, 64>);
static_assert(FileLineVisitor<ChangingVisitor<int>, 64> && FileLineVisitor<ReadingVisitor, 64>);

// Two errors compare by their step and their Errno.
static_assert(FileLinesError{.step = FileLinesStep::open, .error = ::foundation::os::Errno::enoent}
              != FileLinesError{.step = FileLinesStep::read, .error = ::foundation::os::Errno::enoent});

}  // namespace fixy::os
