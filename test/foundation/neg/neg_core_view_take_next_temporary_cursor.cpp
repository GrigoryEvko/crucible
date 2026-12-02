// take_next steps the cursor that a holder keeps.  A temporary cursor ends
// with the full expression, so its step is lost, and a take from it does not
// compile.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    return static_cast<int>(::foundation::core::take_next(values.view().begin()).is_some());
}
