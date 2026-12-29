// A builder of a class template leaves out a field with the initializer
// must_be_given.  The compiler reads the initializer for this builder, so the
// builder does not compile.

#include <foundation/core/MustBeGiven.h>

namespace {

template <class Mark>
struct Frame {
    unsigned peer_cell = ::foundation::core::must_be_given<Mark, unsigned>();
    unsigned own_cell = ::foundation::core::must_be_given<Mark, unsigned>();
};

}  // namespace

int main() {
    Frame<int> const frame{7};
    return frame.own_cell == 0 ? 0 : 1;
}
