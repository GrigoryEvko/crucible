// A CText takes a string literal: its last byte is the terminating zero that
// a call of the kernel reads up to.  An array with no terminating zero is no
// literal, so it stops the build at the call.  A reader of a StaticText reads
// up to its zero too, and its literal form calls the same literal rule of
// foundation/core/Text.h, so the same array stops the build there.

#include <foundation/core/StaticText.h>
#include <foundation/core/Text.h>

inline constexpr char letters[3] = {'a', 'b', 'c'};

int main() {
    constexpr ::foundation::core::CText path{letters};
    constexpr ::foundation::core::StaticText name{letters};
    return static_cast<int>(path.size() + name.view().size());
}
