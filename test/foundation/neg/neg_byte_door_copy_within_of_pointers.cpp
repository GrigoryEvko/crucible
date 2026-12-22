// A copy of pointers inside their own run.  The copy leaves two borrows of one
// object in the run, and no borrow has a tie to the owner of the object.

#include <foundation/core/Region.h>

class RunBrand final {};

inline void move_down(::foundation::core::ViewMut<int*, RunBrand>& run) {
    using ::foundation::core::ElementCount;
    static_cast<void>(::foundation::core::copy_within(run, ::foundation::core::CopySource{ElementCount{2}},
                                                      ElementCount{2},
                                                      ::foundation::core::CopyTarget{ElementCount{0}}));
}

int main() {}
