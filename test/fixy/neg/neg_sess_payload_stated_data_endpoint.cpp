// Negative compile test.  This file must fail to compile.
//
// A class states that it is data with the member session_payload_is_data,
// and it holds a live session endpoint by value beside its pointer to
// void.  The statement admits only the pointer, so the walk still refuses
// the endpoint outside DelegatedSession.
//
// Expected diagnostic: the payload is refused, and the reason names a
// session endpoint outside DelegatedSession.
#include <fixy/Tagged.h>
#include <fixy/session/Handle.h>

namespace neg_sess_payload_stated_data_endpoint_types {
struct Wire {
    [[no_unique_address]] ::fixy::session::MoveOnlyResource one_holder{};
};
using Endpoint = ::fixy::session::SessionHandle<::fixy::session::Recv<int, ::fixy::session::End>, Wire>;
struct StatedBox {
    // The address names bytes of the process, and the statement admits it.
    using session_payload_is_data = void;
    ::fixy::Tagged<void*, ::fixy::tags::source::External> base{};
    Endpoint endpoint;
};
}  // namespace neg_sess_payload_stated_data_endpoint_types

int main() {
    using Delta = ::fixy::session::payload_perm_delta<neg_sess_payload_stated_data_endpoint_types::StatedBox>;
    return static_cast<int>(sizeof(typename Delta::sender_requires));
}
