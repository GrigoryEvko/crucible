// A band names BandDoor as its door, so the keyed constructor of the
// substrate takes only the key of BandDoor.  A class of the caller that
// builds a band through a key of its own, as the body of a mint does, does
// not compile.

#include <fixy/Bands.h>

namespace {

struct my_door {
    [[nodiscard]] static fixy::det_safe::Pure<int> open(int value) noexcept {
        return fixy::det_safe::Pure<int>{::foundation::algebra::grade_key<my_door>{}, value, {}};
    }
};

}  // namespace

int main() { return my_door::open(42).peek(); }
