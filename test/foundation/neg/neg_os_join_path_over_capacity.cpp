// A join of a path proves at compile time that the bounds of its parts fit
// the capacity of the path.  A literal of eight characters and the twenty
// digits of a std::uint64_t need 28 characters, so a path of 24 refuses the
// join, also for a small value.

#include <foundation/os/PathText.h>

#include <cstdint>

int main() {
    ::foundation::os::PathText<24> const path = ::foundation::os::join_path<24>(
        ::foundation::core::TextLiteral{"objects/"}, ::foundation::core::DecimalText{std::uint64_t{7}});
    return static_cast<int>(path.size());
}
