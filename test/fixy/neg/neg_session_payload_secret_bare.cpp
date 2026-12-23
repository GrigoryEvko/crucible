// A classified value on a channel with no named policy.  A fixy::Secret
// inside a class leaves classification at the transport, so the walk
// refuses it outside DeclassifyOnSend.

#include <fixy/Secret.h>
#include <fixy/session/Classified.h>
#include <fixy/session/Flow.h>

namespace sess = ::fixy::session;

namespace {
struct Message {
    ::fixy::Secret<int> key;
    int number = 0;
};
}  // namespace

int main() {
    using Delta = sess::payload_perm_delta<Message>;
    return static_cast<int>(sizeof(typename Delta::sender_requires));
}
