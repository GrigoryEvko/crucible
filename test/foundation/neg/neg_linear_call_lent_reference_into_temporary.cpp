// A body returns a reference to a member of its argument, and the caller
// passes a temporary, which ends with the full expression of the call.  The
// caller stores the reference in an aggregate, so the warning
// dangling-reference of GCC, which reads a reference that a local binds, gives
// nothing, and the body itself is correct for an argument that lives on.  The
// lent door refuses the call, and its deleted twin gives the reason.
#include <foundation/Linear.h>

namespace {
struct Record {
    int key = 0;
    int tag = 0;
};

struct KeyOf {
    int const& operator()(Record const& held) const noexcept { return held.key; }
};

struct Holder {
    int const& key;
};
}  // namespace

int main() {
    Holder const holder{::foundation::linear::call_lent(KeyOf{}, Record{7, 2})};
    return holder.key;
}
