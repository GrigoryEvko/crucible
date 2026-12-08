// A body of update of a FixedArray writes the same array through its name.
// The write of the same element would be lost when the door puts its copy
// back.  The door states the arm gate admit_arm, so a body that reaches a
// writer of the array does not compile.

#include <foundation/core/Array.h>

int main() {
    ::foundation::core::FixedArray<int, 4> array{};
    array.update(::foundation::core::index<0>(), [&array](int& first) noexcept {
        array.set(::foundation::core::index<0>(), 7);
        first += 1;
    });
    return array.at(::foundation::core::index<0>());
}
