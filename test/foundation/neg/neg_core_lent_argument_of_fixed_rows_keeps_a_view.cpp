// The rows of a FixedColumns forward no argument that can keep a borrow of a local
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

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    ::foundation::core::FixedColumns<4, int> const columns{};
    Holder outer{};
    static_cast<void>(::foundation::core::with_rows(
        columns,
        [](auto rows, Holder& other) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            Holder& second = other;
            second.note = local.view();
            return rows.size();
        },
        outer));
    return static_cast<int>(outer.note.size());
}
