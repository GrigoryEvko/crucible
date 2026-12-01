// The loop over a niche Option gives its body a reference to the payload.
// The body assigns the Option, and the reference then names the empty value
// of the niche, a Ref that holds the null pointer.  The rule borrow-match
// reads the body of the loop as an arm and refuses the assignment.  The body
// reads the reference before the assignment and leaves the loop after it,
// because the kind stale-borrow of the rule view-escape refuses each later
// read of the reference or of the cursor of the loop.

#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

namespace fc = ::foundation::core;

namespace {

template <class Held>
int read_after_reset(Held& held) {
    int sum = 0;
    for (auto const& ref : held) {
        sum += *ref;
        held = fc::none;
        break;
    }
    return sum;
}

}  // namespace

int main() {
    int object = 7;
    auto held = fc::some(fc::to(object));
    return read_after_reset(held);
}
