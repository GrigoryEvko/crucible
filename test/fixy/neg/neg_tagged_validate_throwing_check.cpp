// Negative-compile test.  This file must fail to compile.
//
// Violation: a validator whose check can throw opens an External value.
//
// The door runs the check with no catch, and the code of the tree throws no
// exception, so a check that can throw is no validator.

#include <fixy/Tagged.h>

#include <utility>

namespace tags = ::fixy::tags;

struct ThrowingCheck {
    using earned_tag = tags::source::Sanitized;
    [[nodiscard]] static int check(int value) { return value; }
};

int main() {
    auto raw = ::fixy::mint_tagged<tags::source::External>(7);
    auto opened = ::fixy::validate<ThrowingCheck>(std::move(raw));
    return opened.value();
}
