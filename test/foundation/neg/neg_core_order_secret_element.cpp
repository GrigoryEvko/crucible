// Negative-compile test. This file must fail to compile.
//
// order of two Views gives the order of the first pair of elements that
// differ, so its time and its result tell a part of a secret.  A class of a
// secret is no Orderable type, also with an own <=>.
//
// Expected diagnostic: compare the bytes of the two secrets with ct::eq.

#include <foundation/core/Algorithms.h>
#include <foundation/core/Zeroize.h>

#include <compare>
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

    constexpr std::strong_ordering operator<=>(Key const& other) const noexcept { return word_ <=> other.word_; }
};

[[nodiscard]] inline bool is_before(::foundation::core::View<Key const> left,
                                    ::foundation::core::View<Key const> right) noexcept {
    return std::is_lt(::foundation::core::order(left, right));
}

int main() {}
