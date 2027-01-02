// The entry of a program of test/bare/ that links the C library (test/bare/BareLibrary.h).

#include "BareLibrary.h"

int main() { return ::crucible::test::bare::run_bare_program(); }
