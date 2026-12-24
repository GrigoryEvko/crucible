// A reader with a view of const elements does not hold the memory alone, so it cannot take
// the lines.

#include <foundation/core/Array.h>
#include <foundation/core/OwnLines.h>

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    ::foundation::core::own_lines(values.view());
    return 0;
}
