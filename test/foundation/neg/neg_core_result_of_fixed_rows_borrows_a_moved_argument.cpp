// The result of a body over the rows of a FixedColumns borrows no part of an argument that
// the caller moves into the door.
//
// Violation: the argument is a named object with an array and a View, and the caller moves
// it.  The body gives a View of the array through a second name of the argument.  The body
// owns the argument, so the array ends with the call.
//
// Expected diagnostic: the result twin of the door tells that the argument ends with the
// call.

#include <foundation/core/Array.h>
#include <foundation/core/Columns.h>
#include <foundation/core/Region.h>

#include <utility>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
    ::foundation::core::FixedArray<int, 4> own{7, 7, 7, 7};
};
}  // namespace

int main() {
    ::foundation::core::FixedColumns<4, int> const columns{};
    Holder outer{};
    auto const seen = ::foundation::core::with_rows(
        columns,
        [](auto, Holder&& other) noexcept {
            Holder& second = other;
            return second.own.view();
        },
        std::move(outer));
    return static_cast<int>(seen.size());
}
