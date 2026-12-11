// A std::optional that holds a token.  Its reset and its assignment drop the
// token with no door.  The trait refuses the class of the library, so no
// reader of the trait gets an answer for it.

#include <foundation/Linear.h>
#include <foundation/Quarantine.h>

#include <optional>

namespace {

struct[[= ::foundation::linear::linear{}]] Token {
    constexpr Token() noexcept = default;
    Token(const Token&) = delete("a token has one owner");
    Token& operator=(const Token&) = delete("a token has one owner");
    constexpr Token(Token&&) noexcept = default;
    constexpr Token& operator=(Token&&) noexcept { return *this; }
    ~Token() = default;
};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[holds-token-class]: the fixture holds a token in a class of the library, and the trait refuses it")
static_assert(::foundation::linear::is_linear_v<std::optional<Token>>);
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
