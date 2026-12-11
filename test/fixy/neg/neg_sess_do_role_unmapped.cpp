// Negative compile test.  This file must fail to compile.
//
// The sub-protocol names the role Teller, and the call maps no role.  An
// unmapped role that shares a name with a role of the caller would bind to
// it in silence, so the map of a call is total.
//
// Expected diagnostic: [Do_Role_Unmapped].
#include <fixy/session/Do.h>
#include <fixy/session/Projection.h>

namespace s = fixy::session;

// The role and the label have external linkage, because the session folds
// their stable ids.
namespace neg_sess_do_role_unmapped_types {
struct Teller {};
struct Question {};
using Ask = s::Send<s::PeerMsg<Teller, Question, int>, s::End>;
}  // namespace neg_sess_do_role_unmapped_types

using namespace neg_sess_do_role_unmapped_types;

int main() {
    using Called = s::Do<Ask, s::End>;
    static_cast<void>(sizeof(Called*));
    return 0;
}
