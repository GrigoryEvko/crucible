// Negative-compile test. This file must fail to compile.
//
// equal of two Views compares element by element and stops at the first
// difference.  An element that holds a secret by value has no equal, also when
// the class of the element has an own ==.
//
// Expected diagnostic: compare the bytes of the two secrets with ct::eq.

#include <foundation/core/Algorithms.h>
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

    constexpr bool operator==(Key const& other) const noexcept { return word_ == other.word_; }
};

struct Session {
    std::uint32_t peer = 0;
    Key key{};
    constexpr bool operator==(Session const& other) const noexcept { return key == other.key; }
};

[[nodiscard]] inline bool agree(::foundation::core::View<Session const> left,
                                ::foundation::core::View<Session const> right) noexcept {
    return ::foundation::core::equal(left, right);
}

int main() {}
