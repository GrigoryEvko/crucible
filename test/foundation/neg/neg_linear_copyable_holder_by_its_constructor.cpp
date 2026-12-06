// A class that holds a token by value and has a user-provided copy
// constructor.  The copy cannot copy the token, so it builds a second token
// with no move of the first one.  The trait refuses the class, so no reader of
// the trait gets an answer for it.

#include <foundation/Linear.h>

namespace {

struct[[= ::foundation::linear::linear{}]] Token {
    constexpr Token() noexcept = default;
    Token(const Token&) = delete("a token has one owner");
    Token& operator=(const Token&) = delete("a token has one owner");
    constexpr Token(Token&&) noexcept = default;
    constexpr Token& operator=(Token&&) noexcept { return *this; }
    ~Token() = default;
};

struct CopyableHolder {
    Token token;
    CopyableHolder() = default;
    CopyableHolder(CopyableHolder&&) noexcept = default;
    CopyableHolder(const CopyableHolder&) noexcept : token{} {}
};

}  // namespace

static_assert(::foundation::linear::is_linear_v<CopyableHolder>);

int main() { return 0; }
