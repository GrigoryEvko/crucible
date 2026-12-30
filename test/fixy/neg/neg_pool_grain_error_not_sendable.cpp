// Negative compile test.  This file must fail to compile.
//
// The error of a grain states not_sendable{}.  Another member runs the grain, and the
// caller gets the error, so the value would cross to a thread where it has no meaning.
// GrainErrorValue asks for a value that can cross, and the body fails GrainBody.

#include "../stored_borrow_rig.h"
#include "../thread_token_rig.h"

namespace rig = stored_borrow_rig;
using Error = thread_token_rig::SlotOfThread;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope const scope{};
        auto const grain = [](rig::Worker&, rig::core::GrainId) noexcept -> ::fixy::Result<rig::core::Unit, Error> {
            return ::fixy::err(Error{.slot = 1});
        };
        static_cast<void>(
            caller.for_each_grain(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, grain).is_ok());
    });
}
