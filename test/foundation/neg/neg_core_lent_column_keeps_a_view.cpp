// The fill door of the columns lends no tail whose elements can keep a borrow of
// a local of the body.
//
// Violation: the element of the column holds a View, and the body writes a View
// of its own array into a free row.
//
// Expected diagnostic: the store twin of the door gives the reason.

#include <foundation/core/Array.h>
#include <foundation/core/Columns.h>
#include <foundation/core/Region.h>

#include <utility>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    ::foundation::core::FixedColumns<4, Holder> columns{};
    static_cast<void>(columns.fill_tail([](auto tail) noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        for (Holder& held : tail)
            held.note = local.view();
        return std::move(tail);
    }));
    return 0;
}
