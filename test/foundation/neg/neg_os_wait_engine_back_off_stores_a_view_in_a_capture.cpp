// A predicate of a back-off of the wait engine stores no borrow outside its call.
//
// Violation: the predicate captures a View of the caller by reference, and it
// writes a View of its own array through a second name of the object.
//
// Expected diagnostic: the refused overload of the back-off names
// StoresNoBorrowOutside of foundation/core/CaptureStore.h.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/os/WaitEngine.h>

int main() {
    namespace os = ::foundation::os;
    ::foundation::core::View<int const> outer{};
    auto holds = [&outer]() noexcept {
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        ::foundation::core::View<int const>& second = outer;
        second = local.view();
        return true;
    };
    os::BackOffTurns backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until(os::SpinSite::once_wait, backoff, holds);
    return static_cast<int>(outer.size());
}
