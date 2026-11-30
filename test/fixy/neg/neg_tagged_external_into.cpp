// Negative-compile test.  This file must fail to compile.
//
// Violation: a move of the payload out of a value from outside the process
// with into(), before a check.
//
// source::External is a tag that only a validator opens, so into() is
// deleted for it.  The reason names validate, the one door.

#include <fixy/Tagged.h>

#include <utility>

namespace tags = ::fixy::tags;

int main() {
    auto raw = ::fixy::mint_tagged<tags::source::External>(7);
    return std::move(raw).into();
}
