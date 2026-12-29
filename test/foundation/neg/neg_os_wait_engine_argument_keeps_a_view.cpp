// The wait engine lends its predicate and its park no object that can keep a borrow
// of a local of one of them.
//
// Violation: the lent object holds a View, so the predicate could leave a View of
// its own array there.  The engine reads only the types, so this predicate writes
// nothing.
//
// Expected diagnostic: LentWaitPredicate of foundation/os/WaitEngine.h refuses the
// call, and it names LentArgument of foundation/core/CaptureStore.h.

#include <foundation/core/Region.h>
#include <foundation/os/WaitEngine.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    Holder outer{};
    auto holds = [](Holder&) noexcept { return true; };
    auto park = [](Holder&) noexcept { return ::foundation::os::ParkOutcome::gave_up; };
    static_cast<void>(
        ::foundation::os::WaitEngine::spin_then_park_lent(::foundation::os::WaitBudget::zero(), outer, holds, park));
    return static_cast<int>(outer.note.size());
}
