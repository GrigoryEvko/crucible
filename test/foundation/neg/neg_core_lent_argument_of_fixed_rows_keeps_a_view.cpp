// The rows of a FixedColumns forward no argument that can keep a borrow of a local
// of the body.
//
// Violation: the argument is an object of the caller that holds a View.  The body
// could leave a View of its own array there.  The door reads only the types, so
// this body writes nothing.
//
// Expected diagnostic: the argument twin of the door names LentArgument of
// foundation/core/CaptureStore.h.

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
    static_cast<void>(
        ::foundation::core::with_rows(columns, [](auto rows, Holder&) noexcept { return rows.size(); }, outer));
    return static_cast<int>(outer.note.size());
}
