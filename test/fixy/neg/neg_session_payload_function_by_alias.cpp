// A payload that names a std::move_only_function by an alias template of the
// user.  The walk reads the class behind the alias, so a new name for the class
// hides nothing.

#include <fixy/session/Flow.h>

#include <functional>

namespace sess = ::fixy::session;

namespace jobs {
template <class Signature>
using Callback = std::move_only_function<Signature>;
}  // namespace jobs

int main() {
    using Delta = sess::payload_perm_delta<jobs::Callback<void()>>;
    return static_cast<int>(sizeof(typename Delta::sender_requires));
}
