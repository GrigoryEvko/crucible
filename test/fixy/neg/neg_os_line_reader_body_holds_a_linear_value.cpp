// Negative compile test.  This file must fail to compile.
//
// A body of a line runs at most one time, and the door does not consume it,
// so a token that the body holds by value would end with the body after the
// call, where no rule reads it.  The linear twin of with_next_line refuses the
// body with its reason at the call (LinearBody of foundation/core/DoorGates.h).

#include <fixy/Core.h>
#include <fixy/os/Stdio.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
namespace eff = ::foundation::effects;
using ReadCtx =
    eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    ReadCtx const ctx{eff::testing::test()};
    ::fixy::os::LineReader<8> reader;
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    static_cast<void>(reader.with_next_line(ctx, [held = std::move(spent)](::fixy::TextView) noexcept {}));
    return 0;
}
