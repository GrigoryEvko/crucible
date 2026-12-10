// The mint of immutable memory writes the bytes of the memory, which can wait
// in the kernel, so it asks for Block beside IO.  A context that owns IO and
// not Block is refused.

#include <fixy/os/Fs.h>

#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace fe = ::foundation::effects;

namespace {

using IoOnlyCtx = fe::ExecCtx<fe::Test, fe::Row<fe::Effect::Test, fe::Effect::IO>>;

[[maybe_unused]] bool mints(IoOnlyCtx const& ctx, ::foundation::core::View<std::byte const> bytes) {
    return fixy::fs::mint_immutable_memory(ctx, bytes).is_ok();
}

}  // namespace
