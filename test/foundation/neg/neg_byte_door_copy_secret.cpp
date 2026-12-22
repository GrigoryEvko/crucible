// A copy of a run of secrets.  The copy would leave a second secret in memory
// that no holder clears, so the refusal names that reason before each other one.

#include <foundation/core/Region.h>
#include <foundation/core/Zeroize.h>

#include <cstdint>

class[[= ::foundation::core::secret_payload{}]] Key {
    std::uint64_t word_ = 0;

public:
    constexpr Key() noexcept = default;
    Key(Key const&) = delete;
    Key& operator=(Key const&) = delete;
    constexpr Key(Key&& other) noexcept : word_{other.word_} { other.word_ = 0; }
    Key& operator=(Key&&) = delete;
    constexpr ~Key() { ::foundation::core::zeroize_bytes(word_); }
};

inline void copy_keys(::foundation::core::View<Key> target, ::foundation::core::View<Key const> source) {
    ::foundation::core::copy(target, source);
}

int main() {}
