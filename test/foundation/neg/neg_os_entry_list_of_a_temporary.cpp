// Negative-compile test.  This file must fail to compile.
//
// An entry of a sorted list borrows the names that the list owns.  The visit
// of a temporary list would give entries of a list that the full expression
// ends, so the visit of an rvalue list does not compile.
//
// The list is taken by reference, so nothing here has to build one.
//
// Expected diagnostic: the entries borrow the list, which a temporary ends.

#include <foundation/os/Directory.h>

#include <utility>

namespace {

[[maybe_unused]] void attempt(::foundation::os::EntryList&& list) {
    std::move(list).for_each(
        [](::foundation::os::DirectoryEntry const&) noexcept { return ::foundation::os::Visit::proceed; });
}

}  // namespace

int main() { return 0; }
