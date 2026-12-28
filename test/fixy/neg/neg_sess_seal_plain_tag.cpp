// Negative compile test.  This file must fail to compile.
//
// A translation unit says that a loan state is a plain tag, so that a
// hold hands out the parked token of a region that it lent.  The
// predicate is a concept over the element, and a concept has no explicit
// specialization.
//
// Expected diagnostic: the specialization is refused, and it names the
// concept.
#include <fixy/session/Flow.h>
#include <foundation/Quarantine.h>

namespace neg_sess_seal_plain_tag_types {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct RegionBrand {};
}  // namespace neg_sess_seal_plain_tag_types

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[sess-seal-plain-tag-declaration](declaration): the fixture plants a declaration in a base namespace, and a check refuses it")
namespace fixy::session::detail {
template <>
inline constexpr bool PlainTag<
    ::fixy::session::LentOut<neg_sess_seal_plain_tag_types::Region, neg_sess_seal_plain_tag_types::RegionBrand>> = true;
}  // namespace fixy::session::detail
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
