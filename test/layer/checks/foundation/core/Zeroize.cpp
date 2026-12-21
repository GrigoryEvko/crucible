// The compile-time checks of foundation/core/Zeroize.h.

#include <foundation/core/Zeroize.h>

#include <foundation/core/Array.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/List.h>

#include <cstdint>

namespace foundation::core::detail::zeroize_checks {

// A class that carries secret_payload holds a secret, and so does each type
// that holds one by value: as a member, a private member, a base, an element
// of an array, or a member of a member.  A pointer and a reference hold no
// secret by value, and neither does a class with no such part.
struct[[= ::foundation::core::secret_payload{}]] Key {
    std::uint64_t word = 0;

    constexpr Key() noexcept = default;
    Key(Key const&) = delete;
    Key& operator=(Key const&) = delete;
    constexpr Key(Key&& other) noexcept : word{other.word} { zeroize_bytes(other.word); }
    constexpr Key& operator=(Key&& other) noexcept {
        word = other.word;
        zeroize_bytes(other.word);
        return *this;
    }
    constexpr ~Key() { zeroize_bytes(word); }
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

// An owner that keeps its value in an array of bytes, or in a union beside one,
// holds the secret of the value.  The walk reads the type argument of the
// owner, because no member of a HandoffSlot and of an Immortal names it.
class SlotOwner final {};
class SlotRole final {};
struct HoldsSlot final {
    std::uint32_t count = 0;
    HandoffSlot<Key, SlotOwner, SlotRole> slot{};
};
static_assert(HoldsSecret<HandoffSlot<Key, SlotOwner, SlotRole>> && HoldsSecret<HoldsSlot>);
static_assert(HoldsSecret<Immortal<Key>> && HoldsSecret<Immortal<HoldsKey>> && HoldsSecret<FixedList<Key, 2>>);
static_assert(!HoldsSecret<HandoffSlot<Plain, SlotOwner, SlotRole>> && !HoldsSecret<Immortal<Plain>>);
static_assert(!HoldsSecret<Immortal<Key*>>);

}  // namespace foundation::core::detail::zeroize_checks
