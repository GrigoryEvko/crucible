// Negative compile test.  This file must fail to compile.
//
// The body of the fork splits a parent, starts one thread per child and
// rebuilds the parent.  That is the work of mint_permission_fork, so only
// the mint may reach it: the body is a private static member of
// PermissionForkThreads, and the mint is its only friend.
//
// This caller builds everything a fork needs, honestly: a declared
// partition, a background context and noexcept bodies.  So the only
// rejection left is the access check on the body itself.  A body that any
// translation unit could call would start threads under a context that the
// mint refuses.
//
// Expected diagnostic: the body is private within this context.

#include <fixy/concurrent/PermissionFork.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <type_traits>
#include <utility>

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

// The call site of the fork, which the body takes first.
struct Site {};
}  // namespace

int main() {
    auto whole = ::foundation::permissions::mint_permission_root<Whole>();
    ::fixy::thread::ThreadOptions const options{};
    [[maybe_unused]] auto rebuilt = ::fixy::concurrent::PermissionForkThreads::run_<Site, Left, Right>(
        BgCtx{::foundation::effects::testing::bg()}, options, std::move(whole),
        [](auto const& /*left_view*/, auto const&) noexcept {},
        [](auto const& /*right_view*/, auto const&) noexcept {});
    return 0;
}
