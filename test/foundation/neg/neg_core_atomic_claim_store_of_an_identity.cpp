// A claim cell reads the identity of the calling thread itself, so each
// thread stores only its own identity.  The cell has no store that takes an
// identity.

#include <foundation/core/Atomic.h>

int main() {
    ::foundation::core::Atomic<::foundation::core::ThreadIdentity, ::foundation::core::ThreadClaim> claim{};
    claim.store_release(::foundation::core::calling_thread_identity());
    return claim.is_held_by_caller() ? 0 : 1;
}
