// A class of the caller derives from the key of the read verbs, so that the
// class can stand for the key in a call of the hidden friend read_run_ of an
// array.  The key is final, so no class derives from it.

#include <foundation/core/Array.h>

struct ForgedKey : foundation::core::RunReadKey {};

int main() { return 0; }
