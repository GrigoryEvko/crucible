// A payload that is a std::function.  The unit includes <functional> itself,
// because no header of the session layer does.  The walk compares the
// namespace and the name of the class, so it refuses the payload.

#include <fixy/session/Flow.h>

#include <functional>

namespace sess = ::fixy::session;

int main() {
    using Delta = sess::payload_perm_delta<std::function<void()>>;
    return static_cast<int>(sizeof(typename Delta::sender_requires));
}
