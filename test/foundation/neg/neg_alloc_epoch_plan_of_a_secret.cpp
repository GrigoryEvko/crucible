// The plan of an epoch holds only types with no secret.  The end of an epoch ends no
// object and clears no byte, so the next epoch would start over the word of the key.  The
// end of the key runs no code, so the gate must refuse the secret itself.

#include <foundation/alloc/EpochArena.h>
#include <foundation/core/Zeroize.h>

#include <cstdint>

struct[[= ::foundation::core::secret_payload{}]] KeyWord final {
    std::uint64_t word = 0;

    constexpr KeyWord() noexcept {}
    KeyWord(KeyWord const&) = delete("a secret has one holder");
    KeyWord& operator=(KeyWord const&) = delete("a secret has one holder");
    constexpr KeyWord(KeyWord&& other) noexcept : word{other.word} { other.word = 0; }
};

int main() { return sizeof(::foundation::alloc::EpochPlan<KeyWord>) == 1 ? 0 : 1; }
