// Negative compile test.  This file must fail to compile.
//
// A pair names a role that the sub-protocol does not name.  The map would
// rename nothing, and the author meant another role, so the call refuses it.
//
// Expected diagnostic: [Do_Role_Unknown].
#include <fixy/session/Do.h>
#include <fixy/session/Projection.h>

namespace s = fixy::session;

// The roles and the label have external linkage, because the session folds
// their stable ids.
namespace neg_sess_do_role_unknown_types {
struct Teller {};
struct Client {};
struct Server {};
struct Question {};
using Ask = s::Send<s::PeerMsg<Teller, Question, int>, s::End>;
}  // namespace neg_sess_do_role_unknown_types

using namespace neg_sess_do_role_unknown_types;

int main() {
    using Called = s::Do<Ask, s::End, s::As<Teller, Server>, s::As<Client, Server>>;
    static_cast<void>(sizeof(Called*));
    return 0;
}
