// A predicate of the wait engine stores no borrow outside its call.
//
// Violation: the predicate captures a View of the caller by reference, so it could
// leave a View of its own array there.  The engine reads only the types, so this
// predicate stores an empty View.
//
// Expected diagnostic: the refused overload of the wait names
// StoresNoBorrowOutside of foundation/core/CaptureStore.h.

#include <foundation/core/Region.h>
#include <foundation/os/WaitEngine.h>

int main() {
    namespace os = ::foundation::os;
    ::foundation::core::View<int const> outer{};
    auto holds = [&outer]() noexcept {
        outer = ::foundation::core::View<int const>{};
        return true;
    };
    auto gives_up = []() noexcept { return os::ParkOutcome::gave_up; };
    static_cast<void>(os::WaitEngine::spin_then_park(os::WaitBudget::zero(), holds, gives_up));
    return static_cast<int>(outer.size());
}
