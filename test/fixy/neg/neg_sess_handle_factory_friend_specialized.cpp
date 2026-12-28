// Negative compile test.  This file must fail to compile.
//
// A translation unit specializes a class template that sits beside the
// handle factory, DelegatedSession, and calls a builder of the factory
// from the specialization.  The factory befriends no class template, so
// the specialization gets no access, and the builder stays private.  A
// builder in reach would give a handle at any protocol with a permission
// set that no token backs.
//
// Expected diagnostic: the builder is private in this context.
#include <fixy/session/Delegate.h>
#include <foundation/Quarantine.h>

namespace neg_sess_handle_factory_friend_specialized_types {
struct ForgeTag {};
struct Wire {
    int words = 0;
};
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace neg_sess_handle_factory_friend_specialized_types

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[forges-delegatedsession-calls](specialization): the fixture forges a DelegatedSession that calls a builder of the factory")
namespace fixy::session {
template <>
class DelegatedSession<neg_sess_handle_factory_friend_specialized_types::ForgeTag, int, check::Enforced,
                       ::foundation::permissions::EmptyPermSet> {
public:
    static auto forge(neg_sess_handle_factory_friend_specialized_types::Wire wire) {
        auto root =
            ::foundation::permissions::mint_permission_root<neg_sess_handle_factory_friend_specialized_types::Region>();
        return HandleFactory::make_<Recv<int, End>, neg_sess_handle_factory_friend_specialized_types::Wire, void,
                                    check::Enforced, ::foundation::permissions::PermSet<decltype(root)>>(
            wire, HoldFactory::slots_of(std::move(root)), {});
    }
};
}  // namespace fixy::session
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
