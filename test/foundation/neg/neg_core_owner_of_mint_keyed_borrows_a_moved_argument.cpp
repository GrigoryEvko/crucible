// The owner that a maker gives to a holder Keyed borrows no part of an argument that the
// caller moves into the mint.
//
// Violation: the owner is an array of Views, and the argument is a temporary with an
// array.  The maker gives Views of that array through a second name of the argument, so
// the holder would keep Views of an array that ends with the call.
//
// Expected diagnostic: HeldOwnerMake of foundation/core/Keyed.h refuses the maker, and it
// names BorrowsNoRvalueArgument of foundation/core/Choice.h.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Region.h>

namespace {
using IntView = ::foundation::core::View<int const>;

struct Holder {
    IntView note{};
    ::foundation::core::FixedArray<int, 4> own{7, 7, 7, 7};
};
}  // namespace

int main() {
    auto const kept = ::foundation::core::mint_keyed(
        [](auto, Holder&& other) noexcept {
            Holder& second = other;
            return ::foundation::core::FixedArray<IntView, 2>{second.own.view(), second.own.view()};
        },
        Holder{});
    return static_cast<int>(kept.size());
}
