// A constant-time carrier builds its value in its place from a call.  A
// value by copy leaves a copy of the key in a parameter that nothing clears,
// so the constructor from a value is deleted, and its reason names the call.

#include <fixy/session/Classified.h>

#include <fixy/Core.h>

namespace sess = ::fixy::session;

namespace {
struct[[= sess::constant_time_value{}]] AuthTag {
    ::fixy::FixedArray<std::byte, 16> bytes{};
};
}  // namespace

int main() {
    AuthTag const key{};
    sess::CTPayload<AuthTag> tag{key};
    return std::move(tag).declassify_ct<::fixy::tags::secret_policy::WireSerialize>().bytes.size() == 16 ? 0 : 1;
}
