// A claim cell gives no holder with relaxed order.  A relaxed read of a value
// that another thread stored is no read for a value.  The one relaxed read of
// the cell asks if the calling thread holds the claim.

#include <foundation/core/Atomic.h>

int main() {
    ::foundation::core::Atomic<::foundation::core::ThreadIdentity, ::foundation::core::ThreadClaim> claim{};
    return claim.load_relaxed() == ::foundation::core::ThreadIdentity::no_thread ? 0 : 1;
}
