// A predicate of a back-off of the wait engine stores no borrow outside its call.
//
// Violation: the predicate captures a View of the caller by reference, so it could
// leave a View of its own array there.  The engine reads only the types, so this
// predicate stores an empty View.
//
// Expected diagnostic: the refused overload of the back-off names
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
    os::BackOffTurns backoff = os::BackOffTurns::first();
    os::WaitEngine::back_off_until(os::SpinSite::once_wait, backoff, holds);
    return static_cast<int>(outer.size());
}
