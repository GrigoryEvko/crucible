// Negative-compile test. This file must fail to compile.
//
// The monoids of a sharded cell are a closed set: the sum, the maximum, the
// minimum and the bitwise or.  Each one is commutative and associative, so a
// read after the last add does not depend on the order of the slots.  A
// combine of another kind, such as the last value, has no sharded cell.
//
// Expected diagnostic: the constraints of ShardMonoid are not satisfied.

#include <foundation/Sharded.h>

#include <cstdint>

namespace {

struct LastValue {
    template <class T>
    [[nodiscard]] static constexpr T encode(T value) noexcept {
        return value;
    }
    template <class T>
    [[nodiscard]] static constexpr T combine(T /*left*/, T right) noexcept {
        return right;
    }
    template <class T>
    [[nodiscard]] static constexpr T decode(T word) noexcept {
        return word;
    }
};

}  // namespace

int main() {
    ::foundation::ShardedCell<LastValue, std::uint64_t> const cell{};
    static_cast<void>(cell);
    return 0;
}
