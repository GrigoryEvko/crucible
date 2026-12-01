// The body of with_library holds a token by value.  The door calls the body
// one time with no consume, and a refused load calls none, so the token would
// end with the body after the scope, where no rule reads it.  The linear twin
// of the door refuses the body with its reason (LinearBody of
// foundation/core/DoorGates.h).

#include <fixy/os/Loader.h>

#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace fe = ::foundation::effects;

namespace {

using IoBlockCtx = fe::ExecCtx<fe::Test, fe::Row<fe::Effect::Test, fe::Effect::IO, fe::Effect::Block>>;

struct Spent {
    using permission_row = fe::Row<>;
};

[[maybe_unused]] bool loads_with_a_token(IoBlockCtx const& ctx, ::fixy::os::LoaderDiagnostic& diagnostic) {
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    auto const loaded = ::fixy::os::with_library(ctx, "libc.so.6", ::foundation::core::to(diagnostic),
                                                 [held = std::move(spent)](auto const&) noexcept {});
    return loaded.is_ok();
}

}  // namespace

int main() { return 0; }
