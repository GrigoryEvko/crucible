// A body of build_fixed_array holds a reference to an array of a class.  The
// gate does not read the element of an array that it reaches through a
// reference or a pointer, so it cannot tell if an element holds an array of the
// type that the door builds.  It fails closed: the door refuses the body, also
// when the class holds no such array.

#include <foundation/core/Array.h>

namespace {

struct Other {
    int value = 0;
};

template <class Held>
struct Wrap {
    Held held;
};

struct BodyOfArray {
    Wrap<Other (&)[2]> others;
    void operator()(auto run) const noexcept { others.held[0].value = static_cast<int>(run.size()); }
};

void build_beside(Wrap<Other[2]>& others) {
    static_cast<void>(::foundation::core::build_fixed_array<int, 4>(BodyOfArray{{others.held}}));
}

}  // namespace

int main() {
    static_cast<void>(&build_beside);
    return 0;
}
