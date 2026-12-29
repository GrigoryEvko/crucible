// An object of a class template with no initializer leaves out each field with the
// initializer must_be_given, so it does not compile.

#include <foundation/core/MustBeGiven.h>

namespace {

template <class Mark>
struct Frame {
    unsigned own_cell = ::foundation::core::must_be_given<Mark, unsigned>();
};

}  // namespace

int main() {
    Frame<int> frame;
    return frame.own_cell == 0 ? 0 : 1;
}
