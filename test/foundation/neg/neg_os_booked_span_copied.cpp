// Negative-compile test.  This file must fail to compile.
//
// A copy of a booked span would be a second owner of one reservation, and the
// two owners would unmap the span two times.
//
// Expected diagnostic: the deleted copy constructor of the booked span.

#include <foundation/os/PageSource.h>

namespace os = ::foundation::os;

[[maybe_unused]] static void copy(os::BookedSpan const& span) { [[maybe_unused]] os::BookedSpan const second{span}; }

int main() { return 0; }
