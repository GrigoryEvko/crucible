// Negative-compile test.  This file must fail to compile.
//
// The current directory of the process has no name in a header of the base.
// Only src/foundation/os/ProcessPath.cpp names it, and each call there gives
// an absolute path, so no door reads a relative path from the current
// directory.
//
// Expected diagnostic: kAtCurrentDirectory is not a member of foundation::os.

#include <foundation/os/OpenFlags.h>
#include <foundation/os/ProcessPath.h>

int main() { return foundation::os::kAtCurrentDirectory; }
