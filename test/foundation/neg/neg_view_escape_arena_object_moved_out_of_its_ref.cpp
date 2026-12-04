// An object of an arena lives behind its Ref, and a Ref names one object, so a
// move of *token into a local leaves that object moved from.  The rule
// use-after-move reads only names, and the kind moved-use of the rule
// view-escape refuses the read of a member through the arrow after the move.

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

}  // namespace

int main() {
    using Bytes = fc::Quantity<fc::unit::Byte, unsigned long>;
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    fc::BumpArena<NegFamily> arena = fc::mint_bump_arena<NegFamily>(Bytes{4096});
    fc::Ref<Token, NegFamily> const token = arena.make<Token>(alloc);
    [[maybe_unused]] Token const taken{std::move(*token)};
    return token->value;
}
