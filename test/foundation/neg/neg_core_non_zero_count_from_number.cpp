// The constructor of a NonZeroCount from a number is private, so no number
// becomes a count with no check.

#include <foundation/core/NonZeroCount.h>

#include <cstddef>

int main() {
    ::foundation::core::NonZeroCount const count{std::size_t{0}};
    return static_cast<int>(count.raw());
}
