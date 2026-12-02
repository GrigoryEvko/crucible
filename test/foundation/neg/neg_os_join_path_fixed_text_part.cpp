// A FixedText can hold a zero byte, and the kernel reads a path up to its
// first zero, so a join of a path refuses a FixedText part, although its
// bound fits the path.

#include <foundation/os/PathText.h>

int main() {
    ::foundation::core::FixedText<8> const name{"cache"};
    ::foundation::os::PathText<16> const path =
        ::foundation::os::join_path<16>(::foundation::core::TextLiteral{"/tmp/"}, name);
    return static_cast<int>(path.size());
}
