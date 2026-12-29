// A body of build_fixed_array holds an array of pointers to the holder of the
// array that the door builds.  The compiler builds the result in the member of
// that holder, so the body could write the new array through one of the
// pointers, beside the ViewMut of the frame.  The gate reads each element of
// an array that the body holds, so the door refuses the body.

#include <foundation/core/Array.h>

namespace {

struct Named {
    int first = 0;
    ::foundation::core::FixedArray<int, 4> array{};
};

template <class Held>
struct Wrap {
    Held held{};
};

struct BodyOfPointers {
    Wrap<Named* [2]> holders{};
    void operator()(auto run) const noexcept { holders.held[0]->first = static_cast<int>(run.size()); }
};

}  // namespace

int main() {
    Named named{};
    named.array = ::foundation::core::build_fixed_array<int, 4>(BodyOfPointers{{{&named, &named}}});
    return named.first;
}
