// Negative compile test.  This file must fail to compile.
//
// A translation unit says that an endpoint which holds a region can
// receive a second token of it, so that one set holds two owners of the
// region.  The predicate is a concept over the payload walk, and a
// concept has no explicit specialization.
//
// Expected diagnostic: the specialization is refused, and it names the
// concept.
#include <fixy/session/Handle.h>
#include <foundation/Quarantine.h>

namespace neg_sess_seal_handle_admits_recv_types {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct RegionBrand {};
using RegionToken = ::foundation::permissions::Permission<Region, RegionBrand>;
using Moves = ::fixy::session::Transferable<int, Region, RegionBrand>;
}  // namespace neg_sess_seal_handle_admits_recv_types

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[sess-seal-handle-admits-recv](declaration): the fixture plants a declaration in a base namespace, and a check refuses it")
namespace fixy::session::detail {
template <>
inline constexpr bool
    handle_admits_recv_v<::foundation::permissions::PermSet<neg_sess_seal_handle_admits_recv_types::RegionToken>,
                         neg_sess_seal_handle_admits_recv_types::Moves> = true;
}  // namespace fixy::session::detail
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
