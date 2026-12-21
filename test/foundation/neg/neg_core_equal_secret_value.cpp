// Negative-compile test. This file must fail to compile.
//
// equal stops at the first difference, so its time tells how far two secrets
// agree.  A class of a secret is no Equatable type, also with an own ==, and
// the refusal names the compare that takes a constant time.
//
// Expected diagnostic: compare the bytes of the two secrets with ct::eq.

#include <foundation/core/Equatable.h>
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

    constexpr bool operator==(Key const& other) const noexcept { return word_ == other.word_; }
};

[[nodiscard]] inline bool agree(Key const& left, Key const& right) noexcept {
    return ::foundation::core::equal(left, right);
}

int main() {}
