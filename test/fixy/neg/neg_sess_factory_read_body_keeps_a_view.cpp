// HandleFactory::read lends a read view of a region that the handle borrows
// to its body, and hands the handle back.  This body keeps a View in an
// Option that it captures by reference, so the View outlives the read.  The
// store twin of the read of the factory (StoringBody of
// foundation/core/DoorGates.h) refuses the body with its reason.

#include <fixy/Core.h>
#include <fixy/session/Handle.h>

#include <utility>

namespace {
namespace s = ::fixy::session;
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct RegionBrand {};
struct Wire {
    int sent = 0;
};
using Borrows = ::foundation::permissions::PermSet<s::BorrowedIn<Region, RegionBrand>>;
using Head =
    s::SessionHandle<s::Send<s::Released<int, Region, RegionBrand>, s::End>, Wire, void, s::check::Enforced, Borrows>;

[[maybe_unused]] void keep_a_view(Head head, ::fixy::Option<::fixy::View<int const>>& kept) {
    auto back = s::HandleFactory::read<Region>(
        std::move(head), [&kept](auto const& /*view*/) noexcept { kept = ::fixy::some(::fixy::View<int const>{}); });
    static_cast<void>(back);
}
}  // namespace

int main() { return 0; }
