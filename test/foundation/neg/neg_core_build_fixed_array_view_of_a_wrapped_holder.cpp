// A body of build_fixed_array holds a View of a specialization that holds, by
// value, an array of the type that the door builds.  The compiler builds the
// result in the member of one element of that View, so the body could write
// the new array through the View, beside the ViewMut of the frame.  The gate
// reads the target of a borrow by its members, also when the target is a
// specialization, so the door refuses the body.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

namespace {

template <class Held>
struct Wrap {
    Held held;
};

using Ints = ::foundation::core::FixedArray<int, 4>;

struct BodyOfView {
    ::foundation::core::View<Wrap<Ints>> holders;
    void operator()(auto run) const noexcept { static_cast<void>(run.size() + holders.size()); }
};

void build_into(Wrap<Ints>& holder, ::foundation::core::View<Wrap<Ints>> holders) {
    holder.held = ::foundation::core::build_fixed_array<int, 4>(BodyOfView{holders});
}

}  // namespace

int main() {
    static_cast<void>(&build_into);
    return 0;
}
