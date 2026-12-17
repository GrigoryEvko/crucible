// Sentinel TU for foundation/core/Cyclic.h: the counter is free-running, the slot
// is the masked low bits, and the wrap at the type ceiling stays slot
// exact.
//
// The header's self-test pins the anchors.  This TU adds the property
// the header argues for but does not check: over a full lap and past the
// type ceiling, index() always equals raw() mod N, which is what makes
// the unmasked counter safe.

#include <foundation/core/Cyclic.h>

#include <concepts>
#include <cstdint>
#include <type_traits>

namespace {

using ::foundation::core::Cyclic;

using C8 = Cyclic<std::uint32_t, 8>;
using C4x8 = Cyclic<std::uint8_t, 4>;

static_assert(sizeof(C8) == sizeof(std::uint32_t));
static_assert(std::is_trivially_copyable_v<C8>);
static_assert(C8::capacity == 8 && C8::mask == 7);

// A capacity that is not a power of two, or is zero, is not nameable.
template <auto N>
concept CanNameCyclic = requires { typename Cyclic<std::uint32_t, N>; };
static_assert(CanNameCyclic<std::uint32_t{8}>);
static_assert(CanNameCyclic<std::uint32_t{1}>);
static_assert(!CanNameCyclic<std::uint32_t{0}>, "a zero capacity has no slots");
static_assert(!CanNameCyclic<std::uint32_t{6}>, "the mask needs a power of two");

// The counter wraps at the type ceiling, and only an unsigned counter
// wraps without undefined behavior.
template <class T>
concept CanNameCyclicOver = requires { typename Cyclic<T, T{8}>; };

template <class... Counters>
inline constexpr bool names_unsigned_counters_only =
    ((CanNameCyclicOver<Counters> == std::unsigned_integral<Counters>) && ...);

static_assert(names_unsigned_counters_only<std::int8_t, std::uint8_t, std::int16_t, std::uint16_t, std::int32_t,
                                           std::uint32_t, std::int64_t, std::uint64_t>);

// index() is raw() mod N at every step of a full lap and one past it.
[[nodiscard]] consteval bool index_tracks_counter_over_a_lap() noexcept {
    C8 c{};
    for (std::uint32_t step = 0; step < 3u * 8u; ++step) {
        if (c.index() != (c.raw() & C8::mask)) return false;
        if (c.index() != step % 8u) return false;
        c.advance();
    }
    return true;
}
static_assert(index_tracks_counter_over_a_lap());

// The same holds across the type's own ceiling, which is the case the
// header's wrap argument rests on: N divides 2^bits, so the low bits
// are undisturbed by the high-bit wrap.
[[nodiscard]] consteval bool wrap_past_type_ceiling_stays_slot_exact() noexcept {
    C4x8 c{static_cast<std::uint8_t>(250)};
    for (int step = 0; step < 12; ++step) {
        if (c.index() != static_cast<std::uint8_t>(c.raw() & C4x8::mask)) return false;
        c.advance();
    }
    return true;
}
static_assert(wrap_past_type_ceiling_stays_slot_exact());

// index_back(i) walks backwards from the last slot advanced past, and
// every result is a valid slot for any i.
[[nodiscard]] consteval bool index_back_is_always_a_valid_slot() noexcept {
    C8 c{};
    c.advance_by(5);
    for (std::uint32_t i = 0; i < 64u; ++i) {
        if (c.index_back(i) >= C8::capacity) return false;
    }
    return c.index_back(0) == 4u && c.index_back(1) == 3u && c.index_back(4) == 0u && c.index_back(5) == 7u;
}
static_assert(index_back_is_always_a_valid_slot());

int check_runtime_lap() {
    volatile std::uint32_t seed = 0;
    C8 c{static_cast<std::uint32_t>(seed)};
    for (std::uint32_t step = 0; step < 20u; ++step) {
        if (c.index() != step % 8u) return 10;
        if (c.index() != (c.raw() & C8::mask)) return 11;
        c.advance();
    }
    if (c.raw() != 20u) return 12;

    c.advance_by(4);
    if (c.raw() != 24u || c.index() != 0u) return 13;

    return 0;
}

// The anchors the consteval walks pin, run again through a volatile
// seed so the counter is read rather than folded.
int check_runtime_anchors() {
    volatile std::uint32_t seed = 3;
    C8 c{static_cast<std::uint32_t>(seed)};

    if (c.raw() != 3u) return 20;
    if (c.index() != 3u) return 21;
    if (c.index_back(0) != 2u) return 22;
    if (c.index_back(3) != 7u) return 23;

    c.advance();
    if (c.index() != 4u || c.raw() != 4u) return 24;

    c.advance_by(5);
    if (c.raw() != 9u || c.index() != 1u) return 25;

    if (static_cast<std::uint32_t>(c) != 9u) return 26;

    // The wrap at the ceiling of the counter's own type stays slot exact.
    volatile std::uint8_t hi = 255;
    C4x8 n{static_cast<std::uint8_t>(hi)};
    if (n.index() != 3u) return 27;
    n.advance();
    if (n.raw() != 0u || n.index() != 0u) return 28;

    C8 d{};
    if (d.raw() != 0u || d.index() != 0u) return 29;
    C8 e{};
    if (!(d == e)) return 30;
    e.advance();
    if (d == e) return 31;

    return 0;
}

}  // namespace

int main() {
    if (int rc = check_runtime_anchors(); rc != 0) return rc;
    if (int rc = check_runtime_lap(); rc != 0) return rc;

    return 0;
}
