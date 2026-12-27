// The brand that a class states does not keep a local of the body out of a lent
// element.
//
// Violation: the element keeps a loan of a Cell, whose class states its brand.
// The body builds its own Cell, and to() gives a loan with the same brand.  The
// Cell ends with the body, and the list goes back to the caller with the loan.
//
// Expected diagnostic: the twin of the gates names LentElement of
// foundation/core/CaptureStore.h.

#include <foundation/core/Choice.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

#include <utility>

namespace {
struct CellBrand final {};
struct Cell final {
    using brand_type = CellBrand;
    int value = 0;
};
using Kept = ::foundation::core::Option<::foundation::core::Ref<Cell, CellBrand>>;
}  // namespace

int main() {
    ::foundation::core::FixedList<Kept, 1> list{};
    static_cast<void>(list.append(Kept{}));
    auto const back = ::foundation::core::with_mut(std::move(list), [](auto run) noexcept {
        Cell own{7};
        for (Kept& slot : run)
            slot.fill(::foundation::core::to(own));
    });
    return static_cast<int>(back.size());
}
