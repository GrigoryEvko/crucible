// A class that holds a token by value and has a user-provided copy
// assignment.  The assignment keeps the token of the target and leaves the
// token of the source, so two holders seem to own one value.  The concept
// LinearValue reads the trait, and the trait refuses the class.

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

struct AssignableHolder {
    Token token;
    AssignableHolder() = default;
    AssignableHolder(AssignableHolder&&) noexcept = default;
    AssignableHolder& operator=(AssignableHolder&&) noexcept = default;
    AssignableHolder& operator=(const AssignableHolder&) noexcept { return *this; }
};

}  // namespace

static_assert(::foundation::linear::LinearValue<AssignableHolder>);

int main() { return 0; }
