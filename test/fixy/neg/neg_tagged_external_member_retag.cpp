// Negative-compile test.  This file must fail to compile.
//
// Violation: the member retag of a value from outside the process to
// Sanitized, with no check.
//
// The catalog keeps the edge from External to Sanitized, but External is a tag
// that only a validator opens, so the member retag out of it is deleted.  The
// reason names validate, whose validator earns the tag.

#include <fixy/Tagged.h>

#include <utility>

namespace tags = ::fixy::tags;

int main() {
    auto raw = ::fixy::mint_tagged<tags::source::External>(7);
    auto laundered = std::move(raw).retag<tags::source::Sanitized>();
    return laundered.value();
}
