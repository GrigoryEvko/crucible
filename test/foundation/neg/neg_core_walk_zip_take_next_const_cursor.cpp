// take_next steps the cursor that a holder keeps.  A const cursor of a zip
// walk keeps no step, so a take from it does not compile, and the refusal
// gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    auto const pairs = values.view().walk().zip(values.view().walk());
    auto const cursor = pairs.begin();
    return static_cast<int>(take_next(cursor).is_some());
}
