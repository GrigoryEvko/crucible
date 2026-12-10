// The mint of immutable memory takes a View of bytes and no other value.  A
// text is not bytes, and the mint has no overload that converts it.

#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>

#include <foundation/effects/Effect.h>

namespace fe = ::foundation::effects;

namespace {

constexpr ::fixy::TestRunnerCtx kCtx{fe::testing::test()};

[[maybe_unused]] bool mints() {
    return fixy::fs::mint_immutable_memory(kCtx, ::foundation::core::TextView{"bytes"}).is_ok();
}

}  // namespace
