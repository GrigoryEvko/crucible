// take_next steps the cursor that a holder keeps.  A const cursor of an
// IndexRange keeps no step, so a take from it does not compile, and the
// refusal gives the reason.

#include <foundation/core/Index.h>

int main() {
    auto const cursor = foundation::core::IndexRange<3>::begin();
    return static_cast<int>(take_next(cursor).is_some());
}
