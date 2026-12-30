#include "federation_payload.h"

#include <crucible/cipher/ComputationCacheFederation.h>
#include <crucible/cipher/ComputationCache.h>
#include <crucible/cipher/FederationProtocol.h>
#include <crucible/Types.h>
#include <fixy/CanonicalOrder.h>
#include <fixy/Federation.h>
#include <fixy/Stale.h>
#include <fixy/Tagged.h>
#include <foundation/Linear.h>
#include <foundation/core/StableIdentity.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

#include <cstddef>
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using namespace crucible;
using ::crucible::test::payload_of;
namespace fed = crucible::cipher::federation;
namespace eff = ::foundation::effects;

#define ASSERT_TRUE(...) CRUCIBLE_TEST_ASSERT(kTest, (__VA_ARGS__))

// The value of a result that holds one.  A result with an error ends the
// test.
template <class T, class E>
[[nodiscard]] static T value_of(::fixy::Result<T, E> const& result) {
    return result.match([](T const& value) { return value; },
                        [](E const&) -> T { ::fixy::fatal("the result holds an error"); });
}

// A buffer of N bytes.
template <std::size_t N>
using Bytes = ::foundation::core::FixedArray<std::byte, N>;

inline constexpr std::size_t kHeader = fed::FEDERATION_HEADER_BYTES;

// The bytes of the integer values, in order.
template <class... Values>
[[nodiscard]] static constexpr Bytes<sizeof...(Values)> bytes_of(Values... values) {
    return Bytes<sizeof...(Values)>{static_cast<std::byte>(values)...};
}

// The first count bytes of a buffer: the bytes of an entry that a
// serialize wrote.
template <std::size_t N>
[[nodiscard]] static ::fixy::View<std::byte const> prefix(Bytes<N> const& buf CRUCIBLE_LIFETIMEBOUND,
                                                          std::size_t count) {
    return ::fixy::View<std::byte const>{buf.view()}.window(0, count).expect("the count is inside the buffer");
}
template <class Whole, class... Rest>
void prefix(Whole const&&, Rest&&...) = delete("the View borrows the buffer, and a temporary ends with the full "
                                               "expression");

// The key of a federation of the tests: the bytes first, first + 1, and so
// on.
[[nodiscard]] static constexpr fed::FederationHashKey hash_key_from(std::uint8_t first) noexcept {
    Bytes<32> const bytes = ::foundation::core::build_fixed_array<std::byte, 32>([first](auto run) noexcept {
        std::uint8_t next = first;
        for (std::byte& byte : run) {
            byte = static_cast<std::byte>(next);
            ++next;
        }
    });
    return fed::FederationHashKey{::fixy::View<std::byte const, 32>{bytes.view()}};
}

[[nodiscard]] static constexpr fed::FederationHashKey test_hash_key() noexcept { return hash_key_from(0); }

// These fixtures carry their own names rather than the ones the header's
// self-test uses, so a translation unit that runs both has no collision.
// They stand outside the unnamed namespace, because a key refuses a
// function with internal linkage.

namespace test_computation_cache_federation_functions {
[[= ::foundation::reflect::stable_number{1}]] inline void t_unary(int) noexcept {}
[[= ::foundation::reflect::stable_number{2}]] inline void t_binary(int, double) noexcept {}
[[= ::foundation::reflect::stable_number{3}]] inline void t_void() noexcept {}
[[= ::foundation::reflect::stable_number{4}]] inline void t_other(int) noexcept {}  // same signature as t_unary
// The same function as t_unary under another name in another namespace: one
// number and one signature, so one key.
namespace moved {
[[= ::foundation::reflect::stable_number{1}]] inline void t_renamed(int) noexcept {}
}  // namespace moved
}  // namespace test_computation_cache_federation_functions

namespace {
using namespace test_computation_cache_federation_functions;

using R0 = eff::Row<>;
using RBg = eff::Row<eff::Effect::Bg>;
using RIO = eff::Row<eff::Effect::IO>;
using RBgIO = eff::Row<eff::Effect::Bg, eff::Effect::IO>;
using RIOBg = eff::Row<eff::Effect::IO, eff::Effect::Bg>;
using RIOBgIO = eff::Row<eff::Effect::IO, eff::Effect::Bg, eff::Effect::IO>;
using RFull = eff::Row<eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Bg, eff::Effect::Init,
                       eff::Effect::Test>;

// The local cipher permission declares an IO row, so its root is minted
// under a context that admits IO.
using IoCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO>>;

// Each use mints its own root and ends it with the drop door after the call,
// so no token lives in an object of static storage duration.
[[nodiscard]] auto mint_local_cipher_permission() noexcept {
    return ::foundation::permissions::mint_permission_root<::fixy::federation::LocalCipherTag>(
        IoCtx{eff::testing::bg()});
}

// Serializes one entry of FnPtr, Row and Args into the run of a build, with a
// local cipher permission of its own.
template <auto FnPtr, typename Row, typename... Args, typename Run, typename Payload>
[[nodiscard]] auto serialize_with_local_cipher(Run run, Payload payload) noexcept {
    auto permission = mint_local_cipher_permission();
    auto written = fed::serialize_computation_cache_federation_entry<FnPtr, Row, Args...>(permission, test_hash_key(),
                                                                                          std::move(run), payload);
    ::foundation::linear::drop(std::move(permission));
    return written;
}

// True when the text appears in the bytes.  Complexity: the product of
// the two lengths.
[[nodiscard]] bool holds_text(::fixy::View<std::byte const> bytes, ::fixy::TextView text) {
    if (text.size() > bytes.size()) return false;
    for (std::size_t start = 0; start + text.size() <= bytes.size(); ++start) {
        bool is_match = true;
        std::size_t at = start;
        for (char const letter : text) {
            if (*bytes.get(at).expect("the window is inside the bytes") != static_cast<std::byte>(letter)) {
                is_match = false;
                break;
            }
            ++at;
        }
        if (is_match) return true;
    }
    return false;
}
}  // namespace

// The identity of a computation is the toolchain word, then the numbered
// image of the function, of the mark of the computation keys, of the
// canonical row and of each argument type.  It holds no name, so a rename of
// the function or of its namespace keeps the identity and the key.
static void test_t01_identity_reads_numbers_and_no_name() {
    const ::fixy::View<std::byte const> identity = fed::computation_identity<&t_binary, RBgIO, int, double>();
    const auto image =
        ::foundation::core::numbered_identity_image<&t_binary, ::fixy::federation::federated_identity_family,
                                                    fed::ComputationCacheIdentity, eff::canonical_row_t<RBgIO>, int,
                                                    double>();
    const ::fixy::View<std::byte const> numbered_part =
        identity.window(8, identity.size() - 8).expect("the identity holds the word of the toolchain first");
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(numbered_part, ::fixy::View<std::byte const>{image}));
    CRUCIBLE_TEST_ASSERT(kTest, !holds_text(identity, ::foundation::core::stable_function_name_text<&t_binary>()));
    CRUCIBLE_TEST_ASSERT(kTest, !holds_text(identity, ::fixy::TextView{"t_binary"}));
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(fed::computation_identity<&t_unary, RBg, int>(),
                                              fed::computation_identity<&moved::t_renamed, RBg, int>()));
    CRUCIBLE_TEST_ASSERT(kTest, fed::federation_key<&t_unary, RBg, int>(test_hash_key())
                                    == fed::federation_key<&moved::t_renamed, RBg, int>(test_hash_key()));

    ::fixy::check::pass(kTest, "  T01 identity_reads_numbers_and_no_name:      PASSED\n");
}

// Two toolchains give one computation two keys, so a body that one compiler
// made never answers a lookup of another toolchain.  Under one toolchain a
// rename still gives one key, and the key of this build is the key of its
// own toolchain word.
static void test_t01b_toolchains_keep_apart() {
    constexpr std::uint64_t first_toolchain = 0x1111222233334444ULL;
    constexpr std::uint64_t second_toolchain = 0x5555666677778888ULL;
    const auto key_under = [](::fixy::View<std::byte const> identity) noexcept {
        return fed::federation_key_of_bytes(test_hash_key(), identity);
    };
    const fed::FederationKey first =
        key_under(fed::computation_identity_for_toolchain<first_toolchain, &t_unary, RBg, int>());
    const fed::FederationKey second =
        key_under(fed::computation_identity_for_toolchain<second_toolchain, &t_unary, RBg, int>());
    CRUCIBLE_TEST_ASSERT(kTest, !(first == second));
    CRUCIBLE_TEST_ASSERT(
        kTest,
        first == key_under(fed::computation_identity_for_toolchain<first_toolchain, &moved::t_renamed, RBg, int>()));
    CRUCIBLE_TEST_ASSERT(
        kTest, fed::federation_key<&t_unary, RBg, int>(test_hash_key())
                   == key_under(fed::computation_identity_for_toolchain<::foundation::diag::federation_toolchain_tag(),
                                                                        &t_unary, RBg, int>()));

    ::fixy::check::pass(kTest, "  T01b toolchains_keep_apart:                  PASSED\n");
}

// The key is the keyed hash of the identity under the key of the
// federation, so it reads the numbered words and no 64-bit id.
static void test_t02_key_is_the_hash_of_the_identity() {
    const fed::FederationKey key = fed::federation_key<&t_unary, RBg, int>(test_hash_key());
    CRUCIBLE_TEST_ASSERT(
        kTest, key == fed::federation_key_of_bytes(test_hash_key(), fed::computation_identity<&t_unary, RBg, int>()));
    CRUCIBLE_TEST_ASSERT(kTest, key.kind() == fed::FederationHashKind::blake3_keyed);
    CRUCIBLE_TEST_ASSERT(kTest, key.width() == fed::FederationKeyWidth::bytes_32);

    ::fixy::check::pass(kTest, "  T02 key_is_the_hash_of_the_identity:         PASSED\n");
}

// The key of one computation in two federations differs, so an entry of
// one federation does not name a slot of another.
static void test_t03_federation_key_takes_part() {
    CRUCIBLE_TEST_ASSERT(kTest, !(fed::federation_key<&t_unary, R0, int>(hash_key_from(0))
                                  == fed::federation_key<&t_unary, R0, int>(hash_key_from(1))));

    ::fixy::check::pass(kTest, "  T03 federation_key_takes_part:               PASSED\n");
}

static void test_t04_deterministic() {
    static_assert(fed::federation_key<&t_unary, R0, int>(test_hash_key())
                  == fed::federation_key<&t_unary, R0, int>(test_hash_key()));
    ASSERT_TRUE(fed::federation_key<&t_binary, RBgIO, int, double>(test_hash_key())
                == fed::federation_key<&t_binary, RBgIO, int, double>(test_hash_key()));

    ::fixy::check::pass(kTest, "  T04 deterministic:                           PASSED\n");
}

static void test_t05_row_distinguishes() {
    const auto key = test_hash_key();
    CRUCIBLE_TEST_ASSERT(
        kTest, !(fed::federation_key<&t_unary, R0, int>(key) == fed::federation_key<&t_unary, RBg, int>(key)));
    CRUCIBLE_TEST_ASSERT(
        kTest, !(fed::federation_key<&t_unary, R0, int>(key) == fed::federation_key<&t_unary, RIO, int>(key)));
    CRUCIBLE_TEST_ASSERT(
        kTest, !(fed::federation_key<&t_unary, RBg, int>(key) == fed::federation_key<&t_unary, RIO, int>(key)));
    CRUCIBLE_TEST_ASSERT(
        kTest, !(fed::federation_key<&t_unary, RBg, int>(key) == fed::federation_key<&t_unary, RBgIO, int>(key)));
    CRUCIBLE_TEST_ASSERT(
        kTest, !(fed::federation_key<&t_unary, RBgIO, int>(key) == fed::federation_key<&t_unary, RFull, int>(key)));

    ::fixy::check::pass(kTest, "  T05 row_distinguishes:                       PASSED\n");
}

// Two functions of one signature share their 64-bit function id, and
// their names keep them apart.
static void test_t06_fnptr_distinguishes() {
    const auto key = test_hash_key();
    CRUCIBLE_TEST_ASSERT(kTest,
                         !(fed::federation_key<&t_unary, R0, int>(key) == fed::federation_key<&t_other, R0, int>(key)));
    CRUCIBLE_TEST_ASSERT(kTest,
                         !(fed::federation_key<&t_unary, R0, int>(key) == fed::federation_key<&t_void, R0>(key)));

    ::fixy::check::pass(kTest, "  T06 fnptr_distinguishes:                     PASSED\n");
}

static void test_t07_args_distinguishes() {
    const auto key = test_hash_key();
    CRUCIBLE_TEST_ASSERT(
        kTest, !(fed::federation_key<&t_unary, R0, int>(key) == fed::federation_key<&t_unary, R0, float>(key)));
    CRUCIBLE_TEST_ASSERT(kTest, !(fed::federation_key<&t_binary, R0, int, double>(key)
                                  == fed::federation_key<&t_binary, R0, double, int>(key)));

    ::fixy::check::pass(kTest, "  T07 args_distinguishes:                      PASSED\n");
}

// A row is a set of atoms: its order and a repeated atom do not change the
// key.
static void test_t08_row_permutation_invariance() {
    const auto key = test_hash_key();
    ASSERT_TRUE(fed::federation_key<&t_unary, RBgIO, int>(key) == fed::federation_key<&t_unary, RIOBg, int>(key));
    ASSERT_TRUE(fed::federation_key<&t_unary, RBgIO, int>(key) == fed::federation_key<&t_unary, RIOBgIO, int>(key));

    ::fixy::check::pass(kTest, "  T08 row_permutation_invariance:              PASSED\n");
}

static void test_t09_empty_args() {
    const auto key = test_hash_key();
    const fed::FederationKey k_void_empty = fed::federation_key<&t_void, R0>(key);
    const fed::FederationKey k_void_bg = fed::federation_key<&t_void, RBg>(key);
    CRUCIBLE_TEST_ASSERT(kTest, !k_void_empty.is_zero());
    CRUCIBLE_TEST_ASSERT(kTest, !(k_void_empty == k_void_bg));

    ::fixy::check::pass(kTest, "  T09 empty_args:                              PASSED\n");
}

static void test_t10_codec_round_trip() {
    const auto body =
        bytes_of(0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10);

    auto const [written, buf] =
        ::foundation::core::build_fixed_array<std::byte, kHeader + 16>([&body](auto run) noexcept {
            return serialize_with_local_cipher<&t_unary, R0, int>(std::move(run), body.view());
        });
    ASSERT_TRUE(written.is_ok());

    auto view = fed::deserialize_untrusted_federation_entry(prefix(buf, value_of(written)),
                                                            fed::FEDERATION_UNIVERSE_CARDINALITY);
    ASSERT_TRUE(view.is_ok());

    ASSERT_TRUE(value_of(view).header().key == fed::federation_key<&t_unary, R0, int>(test_hash_key()));
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(payload_of(value_of(view)), body.view()));

    ::fixy::check::pass(kTest, "  T10 codec_round_trip:                        PASSED\n");
}

// One function and one argument list across four rows. The streams differ
// because the key differs, so a receiver cannot confuse two rows.
static void test_t11_cross_row_on_wire_distinct() {
    auto const [w0, buf_r0] = ::foundation::core::build_fixed_array<std::byte, kHeader>([](auto run) noexcept {
        return serialize_with_local_cipher<&t_unary, R0, int>(std::move(run), ::fixy::View<std::byte const>{});
    });
    auto const [wb, buf_rbg] = ::foundation::core::build_fixed_array<std::byte, kHeader>([](auto run) noexcept {
        return serialize_with_local_cipher<&t_unary, RBg, int>(std::move(run), ::fixy::View<std::byte const>{});
    });
    auto const [wi, buf_rio] = ::foundation::core::build_fixed_array<std::byte, kHeader>([](auto run) noexcept {
        return serialize_with_local_cipher<&t_unary, RIO, int>(std::move(run), ::fixy::View<std::byte const>{});
    });
    auto const [wbi, buf_rbgio] = ::foundation::core::build_fixed_array<std::byte, kHeader>([](auto run) noexcept {
        return serialize_with_local_cipher<&t_unary, RBgIO, int>(std::move(run), ::fixy::View<std::byte const>{});
    });
    ASSERT_TRUE(w0.is_ok());
    ASSERT_TRUE(wb.is_ok());
    ASSERT_TRUE(wi.is_ok());
    ASSERT_TRUE(wbi.is_ok());

    // Each entry fills its buffer of 48 bytes.
    CRUCIBLE_TEST_ASSERT(kTest, !::fixy::equal(buf_r0.view(), buf_rbg.view()));
    CRUCIBLE_TEST_ASSERT(kTest, !::fixy::equal(buf_r0.view(), buf_rio.view()));
    CRUCIBLE_TEST_ASSERT(kTest, !::fixy::equal(buf_r0.view(), buf_rbgio.view()));
    CRUCIBLE_TEST_ASSERT(kTest, !::fixy::equal(buf_rbg.view(), buf_rio.view()));
    CRUCIBLE_TEST_ASSERT(kTest, !::fixy::equal(buf_rbg.view(), buf_rbgio.view()));
    CRUCIBLE_TEST_ASSERT(kTest, !::fixy::equal(buf_rio.view(), buf_rbgio.view()));

    ::fixy::check::pass(kTest, "  T11 cross_row_on_wire_distinct:              PASSED\n");
}

static void test_t12_key_never_sentinel_or_zero() {
    const auto key = test_hash_key();
    const fed::FederationKey k0 = fed::federation_key<&t_unary, R0, int>(key);
    const fed::FederationKey kb = fed::federation_key<&t_unary, RBg, int>(key);
    const fed::FederationKey ki = fed::federation_key<&t_unary, RIO, int>(key);
    const fed::FederationKey kf = fed::federation_key<&t_unary, RFull, int>(key);

    CRUCIBLE_TEST_ASSERT(kTest, !k0.is_zero() && !k0.is_sentinel());
    CRUCIBLE_TEST_ASSERT(kTest, !kb.is_zero() && !kb.is_sentinel());
    CRUCIBLE_TEST_ASSERT(kTest, !ki.is_zero() && !ki.is_sentinel());
    CRUCIBLE_TEST_ASSERT(kTest, !kf.is_zero() && !kf.is_sentinel());

    ::fixy::check::pass(kTest, "  T12 key_never_sentinel_or_zero:              PASSED\n");
}

static void test_t14_header_smoke_test() {
    auto permission = mint_local_cipher_permission();
    const bool is_smoke_green = fed::computation_cache_federation_smoke_test(permission, test_hash_key());
    ::foundation::linear::drop(std::move(permission));
    CRUCIBLE_TEST_ASSERT(kTest, is_smoke_green);
    ::fixy::check::pass(kTest, "  T14 header_smoke_test:                       PASSED\n");
}

// The decoded payload points into the caller's buffer just past the header
// rather than into a copy.
static void test_t15_payload_aliases_input() {
    const auto body = bytes_of(1, 2, 3, 4, 5, 6, 7, 8);
    auto const [written, buf] =
        ::foundation::core::build_fixed_array<std::byte, kHeader + 16>([&body](auto run) noexcept {
            return serialize_with_local_cipher<&t_unary, R0, int>(std::move(run), body.view());
        });
    ASSERT_TRUE(written.is_ok());

    auto view = fed::deserialize_untrusted_federation_entry(prefix(buf, value_of(written)),
                                                            fed::FEDERATION_UNIVERSE_CARDINALITY);
    ASSERT_TRUE(view.is_ok());
    // The first byte of the payload is the byte of the buffer after the header.
    CRUCIBLE_TEST_ASSERT(
        kTest, ::fixy::same_object(payload_of(value_of(view)).get(0).expect("the payload holds eight bytes"),
                                   buf.get(fed::FEDERATION_HEADER_BYTES).expect("the buffer holds the payload")));

    ::fixy::check::pass(kTest, "  T15 payload_aliases_input:                   PASSED\n");
}

// When the receiver is known to hold the bytes already, only the header need
// cross the wire: the key identifies the entry and the payload is elided.
// The content-addressed carrier stays the size of a span.
static void test_t16_content_addressed_payload_elision() {
    using Payload = fed::ComputationCacheFederationContentAddressedPayload<&t_unary, R0, int>;
    static_assert(::fixy::session::ContentAddressedType<typename Payload::payload_type>);
    static_assert(sizeof(Payload) == sizeof(::fixy::View<std::byte const>));

    const auto body =
        bytes_of(0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF);

    auto const [full_written, full_buf] =
        ::foundation::core::build_fixed_array<std::byte, kHeader + 16>([&body](auto run) noexcept {
            return serialize_with_local_cipher<&t_unary, R0, int>(std::move(run), Payload{body.view()});
        });
    ASSERT_TRUE(full_written.is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, value_of(full_written) == fed::FEDERATION_HEADER_BYTES + body.size());

    auto const [hash_only_written, hash_only_buf] =
        ::foundation::core::build_fixed_array<std::byte, kHeader + 16>([](auto run) noexcept {
            return serialize_with_local_cipher<&t_unary, R0, int>(std::move(run), Payload::hash_only());
        });
    ASSERT_TRUE(hash_only_written.is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, value_of(hash_only_written) == fed::FEDERATION_HEADER_BYTES);

    auto view = fed::deserialize_untrusted_federation_entry(prefix(hash_only_buf, value_of(hash_only_written)),
                                                            fed::FEDERATION_UNIVERSE_CARDINALITY);
    ASSERT_TRUE(view.is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, payload_of(value_of(view)).size() == 0);
    ASSERT_TRUE(value_of(view).header().key == fed::federation_key<&t_unary, R0, int>(test_hash_key()));

    ::fixy::check::pass(kTest, "  T16 content_addressed_payload_elision:       PASSED\n");
}

// Other implementations read the offsets of crucible/cipher/
// FederationProtocol.h, so a field that moves breaks compatibility
// silently.  The reads below pin the magic, the kind, the width and the
// digest of the key.
static void test_wire_byte_offset_stability() {
    const fed::FederationKey key = fed::federation_key<&t_unary, RBgIO, int>(test_hash_key());

    auto const [written, buf] = ::foundation::core::build_fixed_array<std::byte, kHeader>([](auto run) noexcept {
        return serialize_with_local_cipher<&t_unary, RBgIO, int>(std::move(run), ::fixy::View<std::byte const>{});
    });
    ASSERT_TRUE(written.is_ok());
    ASSERT_TRUE(value_of(written) == fed::FEDERATION_HEADER_BYTES);  // empty payload

    CRUCIBLE_TEST_ASSERT(kTest, buf.at(::foundation::core::index<0>()) == std::byte{'C'});
    CRUCIBLE_TEST_ASSERT(kTest, buf.at(::foundation::core::index<12>()) == std::byte{1});
    CRUCIBLE_TEST_ASSERT(kTest, buf.at(::foundation::core::index<13>()) == std::byte{32});
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(prefix(buf, kHeader).window(14, 32).expect("the header holds the digest"),
                                              ::fixy::View<std::byte const>{key.digest()}));

    ::fixy::check::pass(kTest, "  wire_byte_offset_stability:                  PASSED\n");
}

// The effect universe only ever grows: atoms are appended, never removed or
// reordered. The header carries the writer's cardinality, and a receiver with
// a smaller one must refuse the entry, since it may name atoms that receiver
// has no definition for.
//
// The bridge does not stamp that field itself; the serialize path it calls
// does. What is under test is that the refusal still reaches a caller going
// through the bridge.
static void test_cross_universe_cardinality_rejection() {
    constexpr auto current_cardinality = static_cast<std::uint16_t>(::foundation::effects::effect_count);
    static_assert(current_cardinality >= 1u, "The fixture subtracts one to build a smaller receiver cardinality, "
                                             "so the universe must hold at least one atom.");

    const auto body = bytes_of(0xAA, 0xBB, 0xCC, 0xDD);

    auto const [written, buf] =
        ::foundation::core::build_fixed_array<std::byte, kHeader + 16>([&body](auto run) noexcept {
            return serialize_with_local_cipher<&t_unary, RFull, int>(std::move(run), body.view());
        });
    ASSERT_TRUE(written.is_ok());

    // A receiver at the writer's cardinality accepts.
    {
        auto view = fed::deserialize_untrusted_federation_entry(prefix(buf, value_of(written)), current_cardinality);
        ASSERT_TRUE(view.is_ok());
    }

    // One atom short of it refuses.
    {
        auto view = fed::deserialize_untrusted_federation_entry(prefix(buf, value_of(written)),
                                                                static_cast<std::uint16_t>(current_cardinality - 1u));
        ASSERT_TRUE(!view.is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, view.err().expect("the view holds an error")
                                        == crucible::cipher::federation::FederationError::UniverseCardinalityTooHigh);
    }

    ::fixy::check::pass(kTest, "  cross_universe_cardinality_rejection:        PASSED\n");
}

// Two permutations of one row produce equal keys. The serialized bytes have
// to match as well, or the codec would be sensitive to template argument
// order in some way the key projection does not expose.
static void test_row_permutation_byte_invariance() {
    const auto body = bytes_of(0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80);

    auto const [wa, buf_bgio] =
        ::foundation::core::build_fixed_array<std::byte, kHeader + 16>([&body](auto run) noexcept {
            return serialize_with_local_cipher<&t_unary, RBgIO, int>(std::move(run), body.view());
        });
    auto const [wb, buf_iobg] =
        ::foundation::core::build_fixed_array<std::byte, kHeader + 16>([&body](auto run) noexcept {
            return serialize_with_local_cipher<&t_unary, RIOBg, int>(std::move(run), body.view());
        });
    ASSERT_TRUE(wa.is_ok());
    ASSERT_TRUE(wb.is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, value_of(wa) == value_of(wb));

    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(prefix(buf_bgio, value_of(wa)), prefix(buf_iobg, value_of(wb))));

    ::fixy::check::pass(kTest, "  row_permutation_byte_invariance:             PASSED\n");
}

// The saturation case: a row naming every atom of the universe.
static void test_saturation_row_round_trip() {
    const fed::FederationKey k_full = fed::federation_key<&t_unary, RFull, int>(test_hash_key());
    CRUCIBLE_TEST_ASSERT(kTest, !k_full.is_zero());
    CRUCIBLE_TEST_ASSERT(kTest, !k_full.is_sentinel());

    const auto body = bytes_of(0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE, 0xBA, 0xBE, 0x01, 0x02, 0x03, 0x04);
    auto const [written, buf] =
        ::foundation::core::build_fixed_array<std::byte, kHeader + 16>([&body](auto run) noexcept {
            return serialize_with_local_cipher<&t_unary, RFull, int>(std::move(run), body.view());
        });
    ASSERT_TRUE(written.is_ok());

    auto view = fed::deserialize_untrusted_federation_entry(prefix(buf, value_of(written)),
                                                            fed::FEDERATION_UNIVERSE_CARDINALITY);
    ASSERT_TRUE(view.is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, value_of(view).header().key == k_full);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(payload_of(value_of(view)), body.view()));

    ::fixy::check::pass(kTest, "  saturation_row_round_trip:                   PASSED\n");
}

namespace {
namespace co = ::fixy::canonical_order;
using FromUser = ::fixy::tags::source::FromUser;

// Stale sits outside Tagged in the canonical wrapper order.
using CanonStack = ::fixy::Stale<::fixy::Tagged<int, FromUser>>;
// This stack inverts that order.
using InvStack = ::fixy::Tagged<::fixy::Stale<int>, FromUser>;
}  // namespace

static void test_gate_a_canonical_args_accepted() {
    static_assert(fed::ArgsCanonicallyOrdered<int>);
    static_assert(fed::ArgsCanonicallyOrdered<int, double>);
    static_assert(fed::ArgsCanonicallyOrdered<CanonStack>);

    const fed::FederationKey k = fed::federation_key<&t_unary, R0, CanonStack>(test_hash_key());
    CRUCIBLE_TEST_ASSERT(kTest, !k.is_zero());
    CRUCIBLE_TEST_ASSERT(kTest, !k.is_sentinel());

    ::fixy::check::pass(kTest, "  GATE-A canonical_args_accepted:              PASSED\n");
}

// The canonical-order predicate is consulted at the publish boundary, so an
// inverted stack cannot reach the wire. The compile failure itself is the
// negative fixture's job; these assertions witness the predicate.
static void test_gate_b_inverted_args_rejected() {
    static_assert(!co::CanonicallyOrdered<InvStack>, "Tagged outside Stale inverts the canonical wrapper order.");
    static_assert(!fed::ArgsCanonicallyOrdered<InvStack>,
                  "The federation argument gate rejects an inverted wrapper stack.");

    ::fixy::check::pass(kTest, "  GATE-B inverted_args_rejected:               PASSED\n");
}

static void test_gate_c_canonical_stack_deterministic_distinct() {
    const auto key = test_hash_key();
    ASSERT_TRUE(fed::federation_key<&t_unary, R0, CanonStack>(key)
                == fed::federation_key<&t_unary, R0, CanonStack>(key));

    // A wrapped argument keys to its own cache slot and does not collapse
    // onto the bare payload.
    CRUCIBLE_TEST_ASSERT(
        kTest, !(fed::federation_key<&t_unary, R0, CanonStack>(key) == fed::federation_key<&t_unary, R0, int>(key)));

    ::fixy::check::pass(kTest, "  GATE-C canonical_stack_deterministic_distinct: PASSED\n");
}

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_computation_cache_federation — cache bridge\n");
    test_t01_identity_reads_numbers_and_no_name();
    test_t01b_toolchains_keep_apart();
    test_t02_key_is_the_hash_of_the_identity();
    test_t03_federation_key_takes_part();
    test_t04_deterministic();
    test_t05_row_distinguishes();
    test_t06_fnptr_distinguishes();
    test_t07_args_distinguishes();
    test_t08_row_permutation_invariance();
    test_t09_empty_args();
    test_t10_codec_round_trip();
    test_t11_cross_row_on_wire_distinct();
    test_t12_key_never_sentinel_or_zero();
    test_t14_header_smoke_test();
    test_t15_payload_aliases_input();
    test_t16_content_addressed_payload_elision();
    test_wire_byte_offset_stability();
    test_cross_universe_cardinality_rejection();
    test_row_permutation_byte_invariance();
    test_saturation_row_round_trip();
    test_gate_a_canonical_args_accepted();
    test_gate_b_inverted_args_rejected();
    test_gate_c_canonical_stack_deterministic_distinct();
    ::fixy::check::pass(kTest, "test_computation_cache_federation: 22 groups, all passed\n");
    return 0;
}
