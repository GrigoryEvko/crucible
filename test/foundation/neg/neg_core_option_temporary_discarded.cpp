// Negative-compile test.  This file must fail to compile.
//
// Each constructor of an Option is [[nodiscard]], so an expression statement
// that builds an Option and drops it is a compile error.  The class attribute
// covers a call that gives an Option, and the constructors cover T{}, which
// calls no function.  A dropped Option of a linear payload ends the payload
// with no consume.
//
// Expected diagnostic: ignoring the return value of the constructor of
// Option, declared with the attribute nodiscard.

#include <foundation/core/Choice.h>

int main() {
    ::foundation::core::Option<int>{};
    return 0;
}
