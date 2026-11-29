// Negative-compile test. This file must fail to compile.
//
// A ctx-bound combine rebuilds the parent under its context, so the
// context must admit the rows of the parent and of both children.  The
// halves here were split under a context that does IO, and the
// foreground context admits no IO, so the combine's fit concept refuses
// the call.  The shape half of the concept alone admits it, because the
// arguments are one context and two moved tokens.
//
// Expected diagnostic: the combine's fit concept is not satisfied.

#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <type_traits>
#include <utility>

namespace {
struct Left;
struct Right;
struct Whole {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::IO>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::IO>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = ::foundation::effects::Row<::foundation::effects::Effect::IO>;
    using permission_parent = Whole;
};
}  // namespace

int main() {
    namespace eff = ::foundation::effects;
    namespace perm = ::foundation::permissions;
    eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>
        test_ctx{eff::testing::test()};
    auto whole = perm::mint_permission_root<Whole>(test_ctx);
    auto [left, right] = perm::mint_permission_split<Left, Right>(test_ctx, std::move(whole));
    [[maybe_unused]] auto rebuilt = perm::mint_permission_combine<Whole>(::foundation::effects::testing::foreground(),
                                                                         std::move(left), std::move(right));
    return 0;
}
