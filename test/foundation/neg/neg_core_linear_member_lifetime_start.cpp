// A class that holds a linear member by value, and that carries no mark of
// its own.  The trait std::is_implicit_lifetime_v admits the holder, and a
// lifetime start over bytes would make the linear member with no owner.  The
// checked lifetime start reads each member, so it refuses the holder for its
// member.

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

struct Holder {
    Token token{};
    std::uint64_t count = 0;
};

struct TwoWords {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

int main() {
    TwoWords words{};
    static_cast<void>(::foundation::lifetime::start_as_array<Holder>(&words, 1));
    return 0;
}
