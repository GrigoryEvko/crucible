// A class that holds a token by value and cannot move, whose end is no door.
// No move takes the token out, and no door ends the holder, so no code can end
// the token.  The trait refuses the class, so no reader of the trait gets an
// answer for it.

#include <foundation/Linear.h>
#include <foundation/Pinned.h>

namespace {

struct[[= ::foundation::linear::linear{}]] Token {
    constexpr Token() noexcept = default;
    Token(const Token&) = delete("a token has one owner");
    Token& operator=(const Token&) = delete("a token has one owner");
    constexpr Token(Token&&) noexcept = default;
    constexpr Token& operator=(Token&&) noexcept { return *this; }
    ~Token() = default;
};

struct PinnedHolder : ::foundation::Pinned<PinnedHolder> {
    Token token;
};

}  // namespace

static_assert(!::foundation::linear::is_linear_v<PinnedHolder>);

int main() { return 0; }
