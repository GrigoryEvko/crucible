// Negative compile test.  This file must fail to compile.
//
// A caller with no friendship names the body of the fork without calling
// it: it takes the address of one instantiation, which a later call
// through the pointer would use with no access check.  Naming a private
// member is itself the access, so the address is refused where it is
// taken.
//
// Expected diagnostic: the body is private within this context.

#include <fixy/concurrent/PermissionFork.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <type_traits>

namespace {
struct Left;
struct Right;
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole;
};

using BgCtx = ::foundation::effects::detail::ctx_witnesses::BgWitness;

// The brand that the target type names for the region of the fork.
struct WholeBrand {};

struct LeftBody {
    void operator()(auto const& /*left_view*/, auto const&) const noexcept {}
};
struct RightBody {
    void operator()(auto const& /*right_view*/, auto const&) const noexcept {}
};

// The call site of the fork, which the body takes first.
struct Site {};
}  // namespace

int main() {
    // The target type deduces everything after the child pack.
    using Door = ::foundation::core::Result<::foundation::permissions::Permission<Whole, WholeBrand>,
                                            ::fixy::concurrent::RefusedFork<Whole, WholeBrand>> (*)(
        BgCtx const&, ::fixy::thread::ThreadOptions const&, ::foundation::permissions::Permission<Whole, WholeBrand>&&,
        LeftBody&&, RightBody&&) noexcept;
    [[maybe_unused]] Door door = &::fixy::concurrent::PermissionForkThreads::run_<Site, Left, Right>;
    return 0;
}
