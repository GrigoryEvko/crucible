// The rows of a HeapColumns forward no argument that can keep a borrow of a local
// of the body.
//
// Violation: the argument is an object of the caller that holds a View.  The body
// writes a View of its own array through a second name of the argument.
//
// Expected diagnostic: the argument twin of the door names LentArgument of
// foundation/core/CaptureStore.h.

#include <foundation/core/Array.h>
#include <foundation/core/Columns.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    auto const columns = ::foundation::core::mint_heap_columns(::foundation::effects::testing::test().alloc,
                                                               ::foundation::core::ElementCount{2},
                                                               [](std::size_t) noexcept { return 1; });
    Holder outer{};
    static_cast<void>(::foundation::core::with_rows(
        columns.view(),
        [](auto rows, Holder& other) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            Holder& second = other;
            second.note = local.view();
            return rows.size();
        },
        outer));
    return static_cast<int>(outer.note.size());
}
