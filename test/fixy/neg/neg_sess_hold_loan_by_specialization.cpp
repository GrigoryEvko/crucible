// Negative compile test.  This file must fail to compile.
//
// A translation unit specializes PermHold and takes the read loan out of
// a Borrowed from the specialization.  The loan markers befriend only
// HoldFactory, so the specialization gets no access.  With access, the
// loan would reach a reader that no set records as a borrower.  The unit
// names the Borrowed through the lend of a hold.
//
// Expected diagnostic: the loan of the Borrowed is private in this
// context.
#include <fixy/session/Flow.h>
#include <foundation/Quarantine.h>

#include <utility>

namespace neg_sess_hold_loan_by_specialization_types {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct ForgeTag {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace neg_sess_hold_loan_by_specialization_types

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[forges-permhold-takes](specialization): the fixture forges a PermHold that takes the read loan out of a Borrowed")
namespace fixy::session {
template <>
class PermHold<::foundation::permissions::PermSet<neg_sess_hold_loan_by_specialization_types::ForgeTag>> {
public:
    template <class Message>
    static auto steal(Message& message) {
        return std::move(message.loan_);
    }
};
}  // namespace fixy::session
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace neg_sess_hold_loan_by_specialization_types {

namespace fs = ::fixy::session;
namespace fp = ::foundation::permissions;

// The lend of a hold of Region gives a Record, and its first part is the
// message that the hold lends.
struct RegionBrand {};
using Lend =
    decltype(std::declval<fs::PermHold<fp::PermSet<fp::Permission<Region, RegionBrand>>>>().template lend<Region>(0));
using Lent = ::foundation::reflect::pack_at_t<0, Lend::types>;

// The deduced return type instantiates the body of steal.
using Stolen = decltype(fs::PermHold<fp::PermSet<ForgeTag>>::steal(std::declval<Lent&>()));

}  // namespace neg_sess_hold_loan_by_specialization_types

int main() { return 0; }
