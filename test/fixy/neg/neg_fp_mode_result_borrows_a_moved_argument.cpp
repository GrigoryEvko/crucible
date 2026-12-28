// The result of a body of the door run_in_fp_mode borrows no part of an argument that the
// caller moves into the door.
//
// Violation: the argument is a temporary with an array and a View.  The body gives a View
// of the array through a second name of the argument, and the array ends with the call.
//
// Expected diagnostic: the result twin of the door tells that the argument ends with the
// call.

#include <foundation/core/Array.h>
#include <foundation/core/FpMode.h>
#include <foundation/core/Region.h>
#include <foundation/os/FpControl.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
    ::foundation::core::FixedArray<int, 4> own{7, 7, 7, 7};
};
}  // namespace

int main() {
    auto const seen = ::foundation::os::run_in_fp_mode<::foundation::core::kFpModeIeee>(
        [](Holder&& other) noexcept {
            Holder& second = other;
            return second.own.view();
        },
        Holder{});
    return static_cast<int>(seen.size());
}
