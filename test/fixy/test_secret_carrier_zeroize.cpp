// Each secret carrier of the base leaves no byte of its secret in a dead
// object.  A move gives the secret to the target and zeroizes the source,
// and the end of a carrier zeroizes its storage.
//
// Roster
// The carriers of the base are Secret<T>, DeclassifyOnSend<T, Policy> and
// CTPayload<T>.  The test runs each carrier through three hazards:
//
//   move        the source of a move construction holds zero bytes
//   assignment  the source of a move assignment holds zero bytes
//   end         the storage of a carrier holds zero bytes after its end
//
// A Secret has one more door, transform, and one more hazard:
//
//   transform   the callable reads the payload in the storage of the Secret,
//               so the call makes no copy of the payload, and the storage
//               holds zero bytes after the call
//
// The probe reaches a moved-from carrier through a reference, which the rule
// use-after-move does not read, as the owner probes of the base do.  The
// probe of the end builds a carrier in a buffer of bytes that outlives it,
// ends the carrier, and reads the buffer.  The probe first reads the secret
// in the buffer, so a buffer that a carrier never filled does not pass.
//
// A Secret also holds a Linear or an Affine of a key, and it clears the key
// through the clear door of the wrapper, which the two grades share.  The
// probes hold an Affine, which owes no consume, so no probe moves a linear
// value out of a buffer.  They look for a byte of the key pattern in the
// buffer, because the consume state of a tracked wrapper is one more byte of
// 0 or 1 beside the key.

#include <fixy/Core.h>
#include <fixy/Qtt.h>
#include <fixy/Secret.h>
#include <fixy/session/Classified.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Zeroize.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

namespace {

namespace secret_policy = ::fixy::tags::secret_policy;

// The bytes of a key.  Each byte of the pattern is above zero.
struct KeyBytes {
    ::fixy::FixedArray<std::byte, 16> bytes{};
};

struct[[= ::fixy::session::constant_time_value{}]] AuthTag {
    ::fixy::FixedArray<std::byte, 16> bytes{};
};

template <class Bytes>
[[nodiscard]] Bytes pattern() noexcept {
    Bytes value{};
    for (auto const index : value.bytes.indices())
        value.bytes.set(index, static_cast<std::byte>(0xA0u + index.raw()));
    return value;
}

template <class Bytes>
[[nodiscard]] bool is_zero(Bytes const& value) noexcept {
    for (std::byte const byte : value.bytes) {
        if (byte != std::byte{0}) return false;
    }
    return true;
}

template <class Bytes>
[[nodiscard]] bool is_pattern(Bytes const& value) noexcept {
    std::size_t position = 0;
    for (std::byte const byte : value.bytes) {
        if (byte != static_cast<std::byte>(0xA0u + position)) return false;
        ++position;
    }
    return true;
}

// The carrier that a call gives back by reference.  The rule use-after-move
// does not read through it, so a hazard reads a moved-from carrier.
template <class Carrier>
[[nodiscard]] Carrier& through(Carrier& carrier) noexcept {
    return carrier;
}

int failures = 0;

void expect(bool is_held, ::fixy::TextView what) noexcept {
    if (is_held) return;
    ::fixy::report(::fixy::Sink::Err, "  FAILED: {}\n", what);
    ++failures;
}

// The payload of each carrier, read through the one exit of the carrier.
[[nodiscard]] KeyBytes payload_of(::fixy::Secret<KeyBytes>&& carrier) noexcept {
    return std::move(carrier).declassify<secret_policy::HashForCompare>();
}
[[nodiscard]] KeyBytes
payload_of(::fixy::session::DeclassifyOnSend<KeyBytes, secret_policy::WireSerialize>&& carrier) noexcept {
    return std::move(carrier).declassify_for_wire();
}
[[nodiscard]] AuthTag payload_of(::fixy::session::CTPayload<AuthTag>&& carrier) noexcept {
    return std::move(carrier).declassify_ct<secret_policy::WireSerialize>();
}

// One carrier of each kind, with the pattern as its secret.
struct SecretKind {
    using Carrier = ::fixy::Secret<KeyBytes>;
    static constexpr ::fixy::TextView name{"Secret"};
    [[nodiscard]] static Carrier make() noexcept { return ::fixy::mint_secret<KeyBytes>(pattern<KeyBytes>()); }
};

struct DeclassifyOnSendKind {
    using Carrier = ::fixy::session::DeclassifyOnSend<KeyBytes, secret_policy::WireSerialize>;
    static constexpr ::fixy::TextView name{"DeclassifyOnSend"};
    [[nodiscard]] static Carrier make() noexcept { return Carrier{::fixy::mint_secret<KeyBytes>(pattern<KeyBytes>())}; }
};

struct CTPayloadKind {
    using Carrier = ::fixy::session::CTPayload<AuthTag>;
    static constexpr ::fixy::TextView name{"CTPayload"};
    [[nodiscard]] static Carrier make() noexcept {
        return Carrier{[]() noexcept { return pattern<AuthTag>(); }};
    }
};

// The move and the end of each carrier run the zeroize, so none of the three
// is trivial, and none of them throws.
template <class Carrier>
inline constexpr bool zeroizes_on_move_and_end =
    !std::is_trivially_move_constructible_v<Carrier> && !std::is_trivially_move_assignable_v<Carrier>
    && !std::is_trivially_destructible_v<Carrier> && std::is_nothrow_move_constructible_v<Carrier>
    && std::is_nothrow_move_assignable_v<Carrier> && std::is_nothrow_destructible_v<Carrier>;

static_assert(zeroizes_on_move_and_end<SecretKind::Carrier>);
static_assert(zeroizes_on_move_and_end<DeclassifyOnSendKind::Carrier>);
static_assert(zeroizes_on_move_and_end<CTPayloadKind::Carrier>);

template <class Kind>
void check_move() noexcept {
    typename Kind::Carrier source = Kind::make();
    typename Kind::Carrier target{std::move(through(source))};
    expect(is_pattern(payload_of(std::move(target))), "the target of a move holds the secret");
    expect(is_zero(payload_of(std::move(through(source)))), "the source of a move holds zero bytes");
}

template <class Kind>
void check_assignment() noexcept {
    typename Kind::Carrier source = Kind::make();
    typename Kind::Carrier target = Kind::make();
    target = std::move(through(source));
    expect(is_pattern(payload_of(std::move(target))), "the target of a move assignment holds the secret");
    expect(is_zero(payload_of(std::move(through(source)))), "the source of a move assignment holds zero bytes");
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[secret-carrier-leaves]: a secret carrier leaves no byte of its secret in its buffer after its end")
// The storage of a carrier after its end: 1 when each byte is zero, 0 when
// a byte of the secret stays, and 2 when the buffer did not hold the secret
// before the end.  The reads are volatile, so the optimizer reads each byte
// from memory.
template <class Kind>
[[nodiscard]] int storage_after_end() noexcept {
    using Carrier = typename Kind::Carrier;
    alignas(Carrier) unsigned char storage[sizeof(Carrier)] = {};
    Carrier* const carrier = ::new(static_cast<void*>(storage)) Carrier(Kind::make());
    volatile unsigned char const* const bytes = storage;
    bool is_filled = false;
    for (std::size_t index = 0; index < sizeof(Carrier); ++index) {
        is_filled = is_filled || bytes[index] != 0;
    }
    carrier->~Carrier();
    if (!is_filled) return 2;
    for (std::size_t index = 0; index < sizeof(Carrier); ++index) {
        if (bytes[index] != 0) return 0;
    }
    return 1;
}

// Each byte of the key pattern is at or above 0xA0, and each other byte of a
// Secret of a wrapper of a key is 0 or 1 once the key is clear.
constexpr unsigned char kFirstPatternByte = 0xA0u;

// The hazard that the probe of a Secret of an Affine of a key runs.
enum class AffineHazard : unsigned char {
    move,
    transform,
    end,
};

// The buffer of a Secret of an Affine of a key after the hazard: 1 when no
// byte of the key stays, 0 when one stays or the key did not reach the
// target, and 2 when the buffer did not hold the key before the hazard.  The
// probe reads the buffer after a move or a transform before the end of the
// Secret, so the clear of the end cannot hide a missing clear of the move.
// An Affine runs the clear door of a Linear and owes no consume, so the
// probe moves no linear value out of the buffer.
[[nodiscard]] int affine_after(AffineHazard hazard) noexcept {
    using Carrier = ::fixy::Secret<::fixy::Affine<KeyBytes>>;
    alignas(Carrier) unsigned char storage[sizeof(Carrier)] = {};
    Carrier* const carrier = ::new(static_cast<void*>(storage)) Carrier(
        ::fixy::mint_secret_from_call([]() noexcept { return ::fixy::mint_affine<KeyBytes>(pattern<KeyBytes>()); }));
    volatile unsigned char const* const bytes = storage;
    bool is_filled = false;
    for (std::size_t index = 0; index < sizeof(Carrier); ++index) {
        is_filled = is_filled || bytes[index] >= kFirstPatternByte;
    }
    bool is_held = true;
    if (hazard == AffineHazard::move) {
        Carrier target{std::move(*carrier)};
        ::fixy::Affine<KeyBytes> const held = std::move(target).declassify<secret_policy::AuthorizedReplay>();
        is_held = is_pattern(held.peek());
    } else if (hazard == AffineHazard::transform) {
        ::fixy::Secret<int> derived = std::move(*carrier).transform(
            [](::fixy::Affine<KeyBytes>&& payload) noexcept { return is_pattern(payload.peek()) ? 7 : 0; });
        is_held = std::move(derived).declassify<secret_policy::HashForCompare>() == 7;
    } else {
        carrier->~Carrier();
    }
    bool is_cleared = true;
    for (std::size_t index = 0; index < sizeof(Carrier); ++index) {
        is_cleared = is_cleared && bytes[index] < kFirstPatternByte;
    }
    if (hazard != AffineHazard::end) carrier->~Carrier();
    if (!is_filled) return 2;
    return is_cleared && is_held ? 1 : 0;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The facts of one transform of a Secret in a buffer of bytes.
struct TransformFacts {
    bool is_payload = false;
    bool is_in_storage = false;
    bool is_zero_after = false;
    int derived = 0;
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[callable-transform-reads]: the callable of a transform reads the payload in the buffer of the Secret")
// Transforms a Secret in a buffer of bytes with a callable that takes the
// payload as Param.  The callable gives where its parameter lives as its
// result, because a callable of transform writes no object outside it, and
// the probe reads the buffer after the call, before the end of the Secret.
template <class Param>
[[nodiscard]] TransformFacts storage_after_transform() noexcept {
    using Carrier = SecretKind::Carrier;
    alignas(Carrier) unsigned char storage[sizeof(Carrier)] = {};
    Carrier* const carrier = ::new(static_cast<void*>(storage)) Carrier(SecretKind::make());
    std::uintptr_t const first = std::bit_cast<std::uintptr_t>(static_cast<unsigned char*>(storage));
    std::uintptr_t const last = first + sizeof(Carrier);
    ::fixy::Secret<TransformFacts> derived = std::move(*carrier).transform([first, last](Param payload) noexcept {
        std::uintptr_t const address = std::bit_cast<std::uintptr_t>(&payload);
        TransformFacts read{};
        read.is_in_storage = address >= first && address + sizeof(KeyBytes) <= last;
        read.is_payload = is_pattern(payload);
        read.derived = 7;
        return read;
    });
    volatile unsigned char const* const bytes = storage;
    bool is_zero_after = true;
    for (std::size_t index = 0; index < sizeof(Carrier); ++index) {
        is_zero_after = is_zero_after && bytes[index] == 0;
    }
    carrier->~Carrier();
    TransformFacts facts = std::move(derived).declassify<secret_policy::HashForCompare>();
    facts.is_zero_after = is_zero_after;
    return facts;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// A payload that counts each copy and each move of itself.  A payload of
// bytes leaves no trace of a copy, so the count shows the route of a value:
// each copy or move is one more object that holds the bytes of the secret.
struct CountedPayload {
    static inline int copies_and_moves = 0;
    int value = 0;

    constexpr explicit CountedPayload(int initial) noexcept : value{initial} {}
    CountedPayload(CountedPayload const& other) noexcept : value{other.value} { ++copies_and_moves; }
    CountedPayload(CountedPayload&& other) noexcept : value{other.value} { ++copies_and_moves; }
    CountedPayload& operator=(CountedPayload const&) = delete("the probe counts constructions only");
    CountedPayload& operator=(CountedPayload&&) = delete("the probe counts constructions only");
    ~CountedPayload() = default;

    // The clear door of the payload, because a Secret holds only a payload
    // that it can clear (foundation/core/Zeroize.h).
    [[= ::foundation::core::clear_door{}]] constexpr void zeroize() & noexcept {
        ::foundation::core::zeroize_bytes(value);
    }
};

// The mint builds the payload in its place in the Secret, and the transform
// builds the result of its callable in its place in the derived Secret.  So
// no parameter and no local holds a copy of either payload.
void check_payload_route() noexcept {
    CountedPayload::copies_and_moves = 0;
    ::fixy::Secret<CountedPayload> minted = ::fixy::mint_secret<CountedPayload>(7);
    expect(CountedPayload::copies_and_moves == 0, "the mint of a Secret makes no copy and no move of the payload");

    CountedPayload::copies_and_moves = 0;
    ::fixy::Secret<CountedPayload> derived = std::move(minted).transform(
        [](CountedPayload const& payload) noexcept { return CountedPayload{payload.value + 1}; });
    expect(CountedPayload::copies_and_moves == 0,
           "the transform of a Secret builds the result in the derived Secret, with no copy and no move");
    static_cast<void>(std::move(derived).declassify<secret_policy::HashForCompare>());
}

template <class Param>
void check_transform() noexcept {
    TransformFacts const facts = storage_after_transform<Param>();
    expect(facts.is_payload, "the callable of a transform reads the secret");
    expect(facts.is_in_storage, "the callable of a transform reads the payload in the storage of the Secret");
    expect(facts.is_zero_after, "the storage of a Secret holds zero bytes after its transform");
    expect(facts.derived == 7, "the transform gives the value of the callable");
}

template <class Kind>
void check_carrier() noexcept {
    ::fixy::report(::fixy::Sink::Err, "[{}]\n", Kind::name);
    check_move<Kind>();
    check_assignment<Kind>();
    int const end = storage_after_end<Kind>();
    expect(end != 2, "the buffer of the carrier holds the secret before the end");
    expect(end == 1, "the buffer of the carrier holds zero bytes after the end");
}

}  // namespace

int main() {
    check_carrier<SecretKind>();
    check_carrier<DeclassifyOnSendKind>();
    check_carrier<CTPayloadKind>();
    ::fixy::report(::fixy::Sink::Err, "[Secret transform]\n");
    check_transform<KeyBytes&&>();
    check_transform<KeyBytes const&>();
    ::fixy::report(::fixy::Sink::Err, "[Secret payload route]\n");
    check_payload_route();
    ::fixy::report(::fixy::Sink::Err, "[Secret of an Affine]\n");
    int const affine_move = affine_after(AffineHazard::move);
    expect(affine_move != 2, "the buffer of a Secret of an Affine holds the key before the move");
    expect(affine_move == 1, "the source of a move of a Secret of an Affine holds no byte of the key");
    int const affine_transform = affine_after(AffineHazard::transform);
    expect(affine_transform != 2, "the buffer of a Secret of an Affine holds the key before the transform");
    expect(affine_transform == 1, "a Secret of an Affine holds no byte of the key after its transform");
    int const affine_end = affine_after(AffineHazard::end);
    expect(affine_end != 2, "the buffer of a Secret of an Affine holds the key before its end");
    expect(affine_end == 1, "a Secret of an Affine holds no byte of the key after its end");
    if (failures != 0) {
        ::fixy::report(::fixy::Sink::Err, "test_secret_carrier_zeroize: {} failed\n", failures);
        return 1;
    }
    ::fixy::report(::fixy::Sink::Err, "test_secret_carrier_zeroize: all passed\n");
    return 0;
}
