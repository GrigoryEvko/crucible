// A linear class with a trivial move constructor and a trivial destructor is
// an implicit-lifetime type.  A lifetime start over bytes would make a value
// of it with no owner, so the checked lifetime start refuses a class with the
// annotation linear.

#include <foundation/Linear.h>
#include <foundation/core/Array.h>

#include <cstdint>

struct[[= ::foundation::linear::linear{}]] Token {
    Token() = default;
    Token(Token&&) noexcept = default;
    Token& operator=(Token&&) noexcept { return *this; }
    ~Token() = default;

    std::uint64_t word = 0;
};

int main() {
    std::uint64_t bytes = 0;
    static_cast<void>(::foundation::lifetime::start_as_array<Token>(&bytes, 1));
    return 0;
}
