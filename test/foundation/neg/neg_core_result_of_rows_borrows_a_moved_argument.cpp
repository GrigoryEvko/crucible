// The result of a body over the rows of a HeapColumns borrows no part of an argument that
// the caller moves into the door.
//
// Violation: the argument is a temporary with an array and a View.  The body gives a View
// of the array through a second name of the argument, and the array ends with the call.
//
// Expected diagnostic: the result twin of the door tells that the argument ends with the
// call.

#include <foundation/core/Array.h>
#include <foundation/core/Columns.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
    ::foundation::core::FixedArray<int, 4> own{7, 7, 7, 7};
};
}  // namespace

int main() {
    auto const columns = ::foundation::core::mint_heap_columns(::foundation::effects::testing::test().alloc,
                                                               ::foundation::core::ElementCount{2},
                                                               [](std::size_t) noexcept { return 1; });
    auto const seen = ::foundation::core::with_rows(
        columns.view(),
        [](auto, Holder&& other) noexcept {
            Holder& second = other;
            return second.own.view();
        },
        Holder{});
    return static_cast<int>(seen.size());
}
