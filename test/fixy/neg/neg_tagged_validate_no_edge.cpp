// Negative-compile test.  This file must fail to compile.
//
// Violation: a validator that earns Sanitized opens a FromInternal value.
//
// A validator earns its tag along an edge of the catalog from the tag of the
// value.  No edge enters Sanitized from FromInternal, so the door refuses the
// value, and no validator turns a value of the program into a checked one.

#include <fixy/Tagged.h>

#include <utility>

namespace tags = ::fixy::tags;

struct PassThrough {
    using earned_tag = tags::source::Sanitized;
    [[nodiscard]] static constexpr int check(int value) noexcept { return value; }
};

int main() {
    auto internal = ::fixy::mint_tagged<tags::source::FromInternal>(7);
    auto opened = ::fixy::validate<PassThrough>(std::move(internal));
    return opened.value();
}
