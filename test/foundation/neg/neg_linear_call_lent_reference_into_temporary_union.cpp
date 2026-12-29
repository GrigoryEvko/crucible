// A body returns a reference to a member of its argument, which is a union, and the caller
// passes a temporary.  The union holds the member in its own storage, as a class does, so
// the reference would name an object that ended with the full expression of the call.  The
// lent door refuses the call, and its deleted twin gives the reason
// (ReturnsIntoRvalueArgument of foundation/Linear.h).
#include <foundation/Linear.h>

namespace {
union Word {
    int key;
    float share;
};

struct KeyOf {
    int const& operator()(Word const& held) const noexcept { return held.key; }
};

struct Holder {
    int const& key;
};
}  // namespace

int main() {
    Holder const holder{::foundation::linear::call_lent(KeyOf{}, Word{.key = 7})};
    return holder.key;
}
