// The end of a View is the End of its loop, which gives no read and no step.
// So a read of the end, which would read past the last element, does not
// compile.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    ::foundation::core::View<int const> const run = values.view();
    return *run.end();
}
