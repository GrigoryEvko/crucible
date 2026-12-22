// Negative-compile test. This file must fail to compile.
//
// A copy of the bytes of a secret leaves a second secret in memory that no
// holder clears.
//
// Expected diagnostic: the concept ByteCopyElement refuses the kind secret.

#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Zeroize.h>

#include <cstdint>

class[[= ::foundation::core::secret_payload{}]] Key {
    std::uint64_t word_ = 0;

public:
    constexpr explicit Key(std::uint64_t word) noexcept : word_{word} {}
    Key(Key const&) = delete;
    Key& operator=(Key const&) = delete;
    constexpr Key(Key&& other) noexcept : word_{other.word_} { other.word_ = 0; }
    Key& operator=(Key&&) = delete;
    constexpr ~Key() { ::foundation::core::zeroize_bytes(word_); }
};

inline void copy_the_key(Key& to, Key const& from) noexcept {
    ::foundation::os::copy_fixed<sizeof(Key), ::foundation::os::RunRelation::apart>(&to, &from);
}

int main() {}
