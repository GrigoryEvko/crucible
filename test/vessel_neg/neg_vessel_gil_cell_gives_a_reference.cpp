// Negative-compile test.  This file must fail to compile.
//
// The value of a GilCell stays in the frame of its body.  A body that gives a
// reference to the value would let the caller read it after the frame, when
// another thread can hold the GIL.

#include "../../vessel/torch/gil_cell.h"

namespace {
inline constinit crucible::vessel::GilCell<int> cell{};

int read_outside(crucible::vessel::GilHeld const& gil) {
    int& escaped = cell.with(gil, [](int& value) noexcept -> int& { return value; });
    return escaped;
}
}  // namespace

int main() { return crucible::vessel::gil_entry<&read_outside>(); }
