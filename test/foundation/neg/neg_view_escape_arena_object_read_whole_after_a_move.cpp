// An object of an arena lives behind its Ref, and a Ref names one object, so a
// callee that takes *token by a reference and moves it leaves that object moved
// from.  The kind moved-use of the rule view-escape refuses *token as a whole
// argument of a later call.  The two callees stay out of line, so an optimized
// build sees no moved-from object of its own.

#include <foundation/core/BumpArena.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace fc = ::foundation::core;

namespace {

struct[[= ::foundation::brand::arena_family_brand{}]] NegFamily final {};

// A value whose move clears its source and whose end runs no code, so an arena
// keeps it.
struct Token {
    int value = 1;

    Token() noexcept = default;
    Token(Token&& other) noexcept : value{other.value} { other.value = 0; }
    Token& operator=(Token&& other) noexcept {
        value = other.value;
        other.value = 0;
        return *this;
    }
    Token(Token const&) = delete("a token moves");
    Token& operator=(Token const&) = delete("a token moves");
    ~Token() = default;
};

[[gnu::noipa]] Token take_token(Token& token) noexcept { return Token{std::move(token)}; }

[[gnu::noipa]] int read_token(Token const& token) noexcept { return token.value; }

}  // namespace

int main() {
    using Bytes = fc::Quantity<fc::unit::Byte, unsigned long>;
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<NegFamily> arena = fc::mint_bump_arena<NegFamily>(Bytes{4096});
    fc::Ref<Token, NegFamily> const token = arena.make<Token>(alloc);
    [[maybe_unused]] Token const taken = take_token(*token);
    return read_token(*token);
}
