// Negative-compile test.  This file must fail to compile.
//
// Violation: a read of the payload of a value from outside the process with
// value(), before a check.
//
// source::External is a tag that only a validator opens, so value() is
// deleted for it.  The reason names validate, the one door.

#include <fixy/Tagged.h>

namespace tags = ::fixy::tags;

int main() {
    auto const raw = ::fixy::mint_tagged<tags::source::External>(7);
    return raw.value();
}
