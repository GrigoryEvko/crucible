// Negative-compile test.  This file must fail to compile.
//
// A GilCell lends its value only to the holder of the proof of the GIL.  A
// call with the body alone names no proof, so the cell has no door for it.

#include "../../vessel/torch/gil_cell.h"

namespace {
inline constinit crucible::vessel::GilCell<int> cell{};
}  // namespace

int main() {
    return cell.with([](int& value) noexcept { return value; });
}
