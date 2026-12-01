// The end of a zip walk is the End of its loop, which gives no read and no
// step.  So a read of the end, which would read a pair past the two runs,
// does not compile.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    auto const pairs = values.view().walk().zip(values.view().walk());
    auto const end = pairs.end();
    return static_cast<int>(sizeof(*end));
}
