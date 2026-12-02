// take_next steps the cursor that a holder keeps.  A const cursor keeps no
// step, so a take from it does not compile, and the refusal gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

int main() {
    ::foundation::core::FixedArray<int, 4> const values{1, 2, 3, 4};
    auto const cursor = values.view().begin();
    return static_cast<int>(::foundation::core::take_next(cursor).is_some());
}
