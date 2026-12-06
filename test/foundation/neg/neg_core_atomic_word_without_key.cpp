// A word protocol whose from_atomic_word takes no key.  Each caller could then
// make a seat from a word, so the gate refuses the protocol, and no cell holds
// a seat.

#include <foundation/core/Atomic.h>

#include <cstdint>

namespace {

class Seat {
    std::uint32_t number_ = 1;
    constexpr explicit Seat(std::uint32_t number) noexcept : number_{number} {}

public:
    constexpr Seat(Seat const&) noexcept = default;
    constexpr Seat& operator=(Seat const& other) noexcept {
        number_ = other.number_;
        return *this;
    }

    using atomic_word_type = std::uint32_t;
    [[nodiscard]] constexpr atomic_word_type to_atomic_word() const noexcept { return number_; }
    [[nodiscard]] static constexpr Seat from_atomic_word(atomic_word_type word) noexcept { return Seat{word}; }
};

}  // namespace

int main() {
    static_cast<void>(::foundation::core::Atomic<Seat>{}.load_acquire());
    return 0;
}
