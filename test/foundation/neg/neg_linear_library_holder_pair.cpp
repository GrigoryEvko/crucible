// A std::pair that holds a token and a number.  An assignment over the pair
// drops its token with no door.  The concept LinearValue reads the trait, and
// the trait refuses the class of the library.

#include <foundation/Linear.h>
#include <foundation/Quarantine.h>

#include <utility>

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

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[holds-token-class-library-trait]: the fixture holds a token in a class of the library, and the trait refuses it")
static_assert(::foundation::linear::LinearValue<std::pair<Token, int>>);
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return 0; }
