// Negative-compile test.  This file must fail to compile.
//
// Violation: a compare of two values from outside the process, before a
// check.
//
// A compare reads the two payloads, and a careless reader takes a compare for
// a check.  External is a tag that only a validator opens, so its compare is
// deleted.  The reason names validate.

#include <fixy/Tagged.h>

namespace tags = ::fixy::tags;

int main() {
    auto const received = ::fixy::mint_tagged<tags::source::External>(7);
    auto const expected = ::fixy::mint_tagged<tags::source::External>(7);
    return received == expected ? 0 : 1;
}
