// A body of the read of a SharedReader keeps a View in a variable that it
// captures by reference, so the View would outlive the share of the reader.
// The store twin of the read (StoringBody of foundation/core/DoorGates.h)
// refuses the body with its reason.
#include <fixy/session/Flow.h>
#include <foundation/core/Region.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/ReadView.h>

#include <utility>

namespace fp = ::foundation::permissions;
namespace sess = ::fixy::session;

namespace {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    fp::SharedPermissionPool pool{fp::mint_permission_root<Region>()};
    const ::foundation::effects::ExecCtx<::foundation::effects::Test,
                                         ::foundation::effects::Row<::foundation::effects::Effect::Nondet>>
        pool_ctx{::foundation::effects::testing::test()};
    sess::SharedReader reader{pool.lend(pool_ctx).expect("an idle pool lends a share")};
    ::foundation::core::View<int const> kept{};
    static_cast<void>(
        std::move(reader).read([&kept](auto const&) noexcept { kept = ::foundation::core::View<int const>{}; }));
    return static_cast<int>(kept.size());
}
