// The compile-time checks of foundation/core/Zeroize.h.

#include <foundation/core/Zeroize.h>

#include <foundation/core/Array.h>

#include <cstdint>

namespace foundation::core::detail::zeroize_checks {

// A class that carries secret_payload holds a secret, and so does each type
// that holds one by value: as a member, a private member, a base, an element
// of an array, or a member of a member.  A pointer and a reference hold no
// secret by value, and neither does a class with no such part.
struct[[= ::foundation::core::secret_payload{}]] Key {
    std::uint64_t word = 0;
};
struct HoldsKey final {
    std::uint32_t count = 0;
    Key key{};
};
class HidesKey final {
    Key key_{};

public:
    [[nodiscard]] std::uint64_t word() const noexcept { return key_.word; }
};
struct DerivesKey : Key {};
struct HoldsKeys final {
    FixedArray<Key, 2> keys{};
};
struct HoldsHolder final {
    HoldsKey inner{};
};
struct Plain final {
    std::uint64_t word = 0;
};
struct Declared;
static_assert(HoldsSecret<Key> && HoldsSecret<Key const> && HoldsSecret<HoldsKey> && HoldsSecret<HidesKey>);
static_assert(HoldsSecret<DerivesKey> && HoldsSecret<HoldsKeys> && HoldsSecret<HoldsHolder>);
static_assert(HoldsSecret<Key[4]>);
static_assert(!HoldsSecret<Key*> && !HoldsSecret<Key const*> && !HoldsSecret<Key&>);
static_assert(!HoldsSecret<Plain> && !HoldsSecret<std::uint64_t> && !HoldsSecret<Declared>);

}  // namespace foundation::core::detail::zeroize_checks
