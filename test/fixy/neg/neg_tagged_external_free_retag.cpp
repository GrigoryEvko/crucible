// Negative-compile test.  This file must fail to compile.
//
// Violation: the free retag of a value from outside the process to
// Sanitized, with no check.
//
// External is a tag that only a validator opens, so the free retag out of it
// is deleted.  The reason names validate, whose validator earns the tag.

#include <fixy/Tagged.h>

#include <utility>

namespace tags = ::fixy::tags;

int main() {
    auto raw = ::fixy::mint_tagged<tags::source::External>(7);
    static_cast<void>(::fixy::retag<tags::source::Sanitized>(std::move(raw)));
    return 0;
}
