// The build of an element in its place forwards no argument that can keep a borrow
// of a local of the function.
//
// Violation: the argument is an object of the caller that holds a View of int, and
// the array holds doubles, so the argument names no part of the array.  The
// function could leave a View of its own array in the argument.  The door reads
// only the types, so this function writes nothing.
//
// Expected diagnostic: the constraint LentArgument of
// foundation/core/CaptureStore.h refuses the call.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    ::foundation::core::FixedArray<double, 2> numbers{};
    Holder outer{};
    numbers.build_at(::foundation::core::index<0>(), [](Holder&) noexcept { return 3.0; }, outer);
    return static_cast<int>(outer.note.size());
}
