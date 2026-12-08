// A body of update of a FixedArray captures the array and updates the same
// element through a helper.  The outer door then puts back its own copy, and
// the step of the helper is lost.  The arm gate of update refuses a body that
// reaches a writer of a FixedArray of the type of the receiver.

#include <foundation/core/Array.h>
#include <foundation/core/Index.h>

namespace core = ::foundation::core;

namespace {

void add_ten(core::FixedArray<int, 2>& array, core::Index<2> at) noexcept {
    array.update(at, [](int& element) noexcept { element += 10; });
}

}  // namespace

int main() {
    core::FixedArray<int, 2> numbers{};
    numbers.update(core::index<0>(), [&numbers](int& element) noexcept {
        add_ten(numbers, core::index<0>());
        element += 1;
    });
    return numbers.at(core::index<0>());
}
