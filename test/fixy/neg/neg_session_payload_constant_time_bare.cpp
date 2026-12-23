// A constant-time value on a channel outside its carrier.  A bare value
// offers == and element access, which can branch on the content.

#include <fixy/Secret.h>
#include <fixy/session/Classified.h>
#include <fixy/session/Flow.h>

#include <cstddef>

namespace sess = ::fixy::session;

namespace {
struct[[= sess::constant_time_value{}]] AuthTag {
    std::byte bytes[16]{};
};
struct Message {
    int number = 0;
    AuthTag tag{};
};
}  // namespace

int main() {
    using Delta = sess::payload_perm_delta<Message>;
    return static_cast<int>(sizeof(typename Delta::sender_requires));
}
