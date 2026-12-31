// Negative-compile test. This file must fail to compile.
//
// A CallRef borrows a callable of the frame that builds it.  A Box of a CallRef
// can leave that frame, so a call through it would read a closure that ended.
//
// Expected diagnostic: the constraints of StorableObject are not satisfied.

#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace {

using Call = ::foundation::core::CallRef<int(int) noexcept>;

[[nodiscard]] int call_an_ended_closure(::foundation::core::Alloc alloc, int start) noexcept {
    ::foundation::core::Option<::foundation::core::Box<Call>> kept{};
    {
        auto add = [&start](int more) noexcept { return start + more; };
        kept = ::foundation::core::some(::foundation::core::mint_box<Call>(alloc, add));
    }
    return kept.match([](::foundation::core::Box<Call> const& call) noexcept { return (*call)(1); },
                      []() noexcept { return 0; });
}

}  // namespace

int main() { return call_an_ended_closure(::foundation::effects::testing::test().alloc, 1); }
