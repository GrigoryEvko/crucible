// A class that holds a token as its base, deletes its move, and has a
// destructor with no door annotation.  The token can never leave the holder,
// and the end of the holder drops it.  The concept LinearValue reads the trait,
// and the trait refuses the class.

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

struct HoldsTokenAsBase : Token {
    HoldsTokenAsBase() = default;
    HoldsTokenAsBase(HoldsTokenAsBase&&) = delete("the holder keeps its place");
    ~HoldsTokenAsBase() {}
};

}  // namespace

static_assert(!::foundation::linear::LinearValue<HoldsTokenAsBase>);

int main() { return 0; }
