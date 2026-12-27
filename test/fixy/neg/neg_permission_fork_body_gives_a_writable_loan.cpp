// Negative compile test.  This file must fail to compile.
//
// The fork on threads gives the value of each body back to its caller (the
// value of a body of foundation/permissions/PermissionFork.h).  The value
// crosses from the thread of the body to the caller, so it is Sendable.  A loan
// of an outer call through which one can write its object is not Sendable, so
// the fork refuses a body that gives one.  The body captures nothing, so only the
// rule of the value refuses it.

#include <fixy/concurrent/PermissionFork.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <utility>

using Bytes = ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>;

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

using BgCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Bg,
    ::foundation::effects::Row<::foundation::effects::Effect::Bg, ::foundation::effects::Effect::Alloc>>;
}  // namespace

int main() {
    namespace fp = ::foundation::permissions;
    return ::foundation::core::with_bump_arena(
        ::foundation::effects::testing::test().alloc, Bytes{4096}, []<class Outer>(Outer&) noexcept -> int {
            using Loan = ::foundation::core::Ref<int, typename Outer::brand_type>;
            auto whole = fp::mint_permission_root<Whole>();
            [[maybe_unused]] auto rebuilt = ::fixy::concurrent::mint_permission_fork<Left, Right>(
                BgCtx{::foundation::effects::testing::bg()}, std::move(whole),
                [](auto const& /*left_view*/, auto const&) noexcept -> Loan {
                    ::foundation::core::fatal("no thread runs the body");
                },
                [](auto const& /*right_view*/, auto const&) noexcept {});
            return 0;
        });
}
