// The bytes of a constant-time carrier are private to fixy::session::eq.  A
// caller that reads them could copy a key past its zeroize, or compare them
// with a comparison that exits early, so a read of the bytes does not
// compile.

#include <fixy/session/Classified.h>

#include <fixy/Core.h>

namespace sess = ::fixy::session;

namespace {
struct[[= sess::constant_time_value{}]] AuthTag {
    ::fixy::FixedArray<std::byte, 16> bytes{};
};
}  // namespace

int main() {
    sess::CTPayload<AuthTag> tag{[]() noexcept { return AuthTag{}; }};
    return tag.bytes().size() == 16 ? 0 : 1;
}
