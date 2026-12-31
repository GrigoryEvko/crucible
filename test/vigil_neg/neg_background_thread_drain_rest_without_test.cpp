// Negative-compile test.  This file must fail to compile.
//
// The door that fixes the rest of the drain stage takes a context that owns
// Test, so no product code lengthens the time that an op waits for the drain.
// The start context of a pipeline owns no Test.

#include <crucible/BackgroundThread.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

struct Scope final {};

// The handle is a parameter, so the fixture builds no ring and no log.
[[maybe_unused]] void fix_with_a_start_context(crucible::BackgroundThread::Stopped<Scope>& stopped) {
    stopped.fix_drain_rest(::fixy::InitLoadCtx{::foundation::effects::testing::init()},
                           ::fixy::Quantity<::fixy::unit::Nanosecond, std::uint64_t>{std::uint64_t{1}});
}

}  // namespace

int main() { return 0; }
