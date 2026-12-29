// A class that is no template uses must_be_given.  The compiler reads the
// initializer at once there, also when each builder gives the field, so the use is
// an error at its own line, and the text names the two other forms.

#include <foundation/core/MustBeGiven.h>

namespace {

struct Frame {
    unsigned own_cell = ::foundation::core::must_be_given<int, unsigned>();
};

}  // namespace

int main() {
    Frame const frame{7};
    return frame.own_cell == 7 ? 0 : 1;
}
