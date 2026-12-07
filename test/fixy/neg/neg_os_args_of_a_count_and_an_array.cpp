// Negative-compile test.  This file must fail to compile.
//
// The argument door takes no count and no array from a caller.  A count
// past the array that a caller gave made the door read past the array, so
// args() reads the two words that the C library gave the process, and the
// door of two words is gone.

#include <fixy/os/Args.h>

int main() { return static_cast<int>(::fixy::os::args(3, nullptr).size()); }
