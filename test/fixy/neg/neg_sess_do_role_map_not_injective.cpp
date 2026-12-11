// Negative compile test.  This file must fail to compile.
//
// The two roles of the sub-protocol go to one role of the caller, so two
// distinct peers would become one.  The call refuses the map.
//
// Expected diagnostic: [Do_Role_Map_Not_Injective].
#include <fixy/session/Do.h>
#include <fixy/session/Projection.h>

namespace s = fixy::session;

// The roles and the label have external linkage, because the session folds
// their stable ids.
namespace neg_sess_do_role_map_not_injective_types {
struct Teller {};
struct Asker {};
struct Server {};
struct Question {};
using Ask = s::Send<s::PeerMsg<Teller, Question, int>,
                    s::Select<s::Sender<Asker>, s::Send<int, s::End>, s::Send<bool, s::End>>>;
}  // namespace neg_sess_do_role_map_not_injective_types

using namespace neg_sess_do_role_map_not_injective_types;

int main() {
    using Called = s::Do<Ask, s::End, s::As<Teller, Server>, s::As<Asker, Server>>;
    static_cast<void>(sizeof(Called*));
    return 0;
}
