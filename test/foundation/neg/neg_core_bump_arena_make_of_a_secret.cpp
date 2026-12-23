// An arena gives an object only of a type that holds no secret.  The arena ends no
// object and clears no byte, so the word of the key would go back to the heap in a free
// block.  The end of the key runs no code, so the gate must refuse the secret itself.

#include <foundation/core/BumpArena.h>
#include <foundation/core/Zeroize.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};

struct[[= ::foundation::core::secret_payload{}]] KeyWord final {
    std::uint64_t word = 0;

    constexpr KeyWord() noexcept {}
    KeyWord(KeyWord const&) = delete("a secret has one holder");
    KeyWord& operator=(KeyWord const&) = delete("a secret has one holder");
    constexpr KeyWord(KeyWord&& other) noexcept : word{other.word} { other.word = 0; }
};

int main() {
    auto arena = ::foundation::core::mint_bump_arena<Family>(
        ::foundation::core::Quantity<::foundation::core::unit::Byte, std::size_t>{4096});
    auto const key = arena.make<KeyWord>(::foundation::effects::testing::test().alloc);
    return key->word == 0 ? 0 : 1;
}
