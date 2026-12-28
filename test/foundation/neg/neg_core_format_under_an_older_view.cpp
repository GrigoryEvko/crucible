// A second format into one text ends the view that the first one gave.
//
// Violation: the program reads the first view after the second format, so the
// view shows characters of the second text.
//
// Expected diagnostic: the borrow check names the read and the second call.

#include <foundation/core/Format.h>
#include <foundation/core/Text.h>

int main() {
    ::foundation::core::FixedText<32> buffer{};
    ::foundation::core::TextView const first =
        ::foundation::core::format(buffer, "x{}", 1).expect("the text fits the buffer");
    ::foundation::core::TextView const second =
        ::foundation::core::format(buffer, "y{}", 22).expect("the text fits the buffer");
    return first.size() == second.size() ? 1 : 0;
}
