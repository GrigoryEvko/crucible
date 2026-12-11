// SPDX-License-Identifier: Apache-2.0
//
// Sentinel TU for foundation/reflect.  The check files of Enumerate.h and
// Hash.h carry their static_asserts.  This file includes both headers and
// runs a run-time body for each.  It drives the enumerate helpers and pin_enum
// over a local enum and pins the two id properties that a cache key rests
// on.  It also makes sure that the Murmur3 finalizer maps a non-zero seed
// to a non-zero hash, which the zero-means-empty slot conventions need.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/EnumName.h>
#include <foundation/reflect/EnumPins.h>
#include <foundation/reflect/Enumerate.h>
#include <foundation/reflect/Hash.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <type_traits>

// The two types whose ids are compared below.  They stand outside the
// unnamed namespace, because a stable id refuses a type with internal
// linkage.
namespace test_reflect_types {
struct Alpha {};
struct Beta {};
}  // namespace test_reflect_types

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace dc = ::foundation::decide;
namespace fr = ::foundation::reflect;

// A local enum with one zero enumerator, three single-bit enumerators and
// one composite, so that the single-bit filter sees every case.
enum class Lamp : std::uint8_t {
    Off = 0x00,
    Red = 0x01,
    Green = 0x02,
    Blue = 0x04,
    Magenta = 0x05,
};

using LampWord = std::underlying_type_t<Lamp>;

static_assert(fr::ScopedEnum<Lamp>);
static_assert(!fr::ScopedEnum<LampWord>);

static_assert(fixy::enumerator_name_text(Lamp::Off).expect("an enumerator holds the value") == "Off");
static_assert(fixy::enumerator_name_text(Lamp::Red).expect("an enumerator holds the value") == "Red");
static_assert(fixy::enumerator_name_text(Lamp::Magenta).expect("an enumerator holds the value") == "Magenta");
static_assert(fixy::enumerator_name_text(static_cast<Lamp>(0x06)).is_none());

// enum_count derives from the enumerator list, and enum_name_text answers
// the sentinel where enumerator_name_text answers no value.  The sentinel
// spells the unqualified enum name.
static_assert(fr::enum_count<Lamp> == 5);
static_assert(fixy::unknown_enum_text<Lamp> == "<unknown Lamp>");
static_assert(fixy::enum_name_text(Lamp::Off) == "Off");
static_assert(fixy::enum_name_text(Lamp::Magenta) == "Magenta");
static_assert(fixy::enum_name_text(static_cast<Lamp>(0x06)) == "<unknown Lamp>");
static_assert(fixy::enum_name_text(static_cast<Lamp>(0x06)) == fixy::unknown_enum_text<Lamp>);

// A pin table deduces its enum and holds the full underlying width.  The
// table for Lamp pins every value, and each table below drifts from it
// in one way.
inline constexpr std::array<fr::enum_pin<Lamp>, 5> lamp_pins{
    {{"Off", 0x00}, {"Red", 0x01}, {"Green", 0x02}, {"Blue", 0x04}, {"Magenta", 0x05}}};
static_assert(fr::pin_enum(lamp_pins));

inline constexpr std::array<fr::enum_pin<Lamp>, 5> lamp_pins_blue_moved{
    {{"Off", 0x00}, {"Red", 0x01}, {"Green", 0x02}, {"Blue", 0x08}, {"Magenta", 0x05}}};
static_assert(!fr::pin_enum(lamp_pins_blue_moved));

inline constexpr std::array<fr::enum_pin<Lamp>, 4> lamp_pins_magenta_missing{
    {{"Off", 0x00}, {"Red", 0x01}, {"Green", 0x02}, {"Blue", 0x04}}};
static_assert(!fr::pin_enum(lamp_pins_magenta_missing));

// A counter wider than a byte: a value that differs only above the low
// byte is caught.
enum class Stride : std::uint16_t {
    Short = 0x0010,
    Long = 0x1010,
};

inline constexpr std::array<fr::enum_pin<Stride>, 2> stride_pins{{{"Short", 0x0010}, {"Long", 0x1010}}};
static_assert(fr::pin_enum(stride_pins));

inline constexpr std::array<fr::enum_pin<Stride>, 2> stride_pins_low_byte_only{{{"Short", 0x0010}, {"Long", 0x0010}}};
static_assert(!fr::pin_enum(stride_pins_low_byte_only));

// A value pin names each enumerator through the language and pins its value
// alone.  The table for Lamp pins every value, and each table below drifts
// from it in one way.
template <std::size_t N>
using LampValuePins = ::foundation::core::FixedArray<fr::enum_value_pin<Lamp>, N>;
static_assert(fr::pin_enum_values(LampValuePins<5>{
    {Lamp::Off, 0x00}, {Lamp::Red, 0x01}, {Lamp::Green, 0x02}, {Lamp::Blue, 0x04}, {Lamp::Magenta, 0x05}}));
static_assert(
    !fr::pin_enum_values(LampValuePins<5>{
        {Lamp::Off, 0x00}, {Lamp::Red, 0x01}, {Lamp::Green, 0x02}, {Lamp::Blue, 0x08}, {Lamp::Magenta, 0x05}}),
    "Blue moved");
static_assert(!fr::pin_enum_values(LampValuePins<4>{
                  {Lamp::Off, 0x00}, {Lamp::Red, 0x01}, {Lamp::Green, 0x02}, {Lamp::Blue, 0x04}}),
              "Magenta missing");
static_assert(!fr::pin_enum_values(LampValuePins<5>{
                  {Lamp::Off, 0x00}, {Lamp::Red, 0x01}, {Lamp::Red, 0x01}, {Lamp::Blue, 0x04}, {Lamp::Magenta, 0x05}}),
              "Red twice");

// Lamp with each enumerator renamed and each value kept.  The name pin of
// Lamp cannot name it, and its value pin, with the new spellings that the
// compiler asks for, keeps each value of Lamp.
enum class Light : std::uint8_t {
    Dark = 0x00,
    Crimson = 0x01,
    Lime = 0x02,
    Navy = 0x04,
    Violet = 0x05,
};
static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<Light>, 5>{
    {Light::Dark, 0x00}, {Light::Crimson, 0x01}, {Light::Lime, 0x02}, {Light::Navy, 0x04}, {Light::Violet, 0x05}}));

[[nodiscard]] consteval int count_lamp_enumerators() noexcept {
    int n = 0;
    fr::for_each_enumerator_value<Lamp>([&](Lamp) noexcept { ++n; });
    return n;
}
static_assert(count_lamp_enumerators() == 5);

[[nodiscard]] consteval int count_lamp_single_bit_enumerators() noexcept {
    int n = 0;
    fr::for_each_single_bit_enumerator_value<Lamp>([&](Lamp) noexcept { ++n; });
    return n;
}
static_assert(count_lamp_single_bit_enumerators() == 3);

// The walk with names gives each value with its own identifier.
[[nodiscard]] consteval bool lamp_walk_names_each_value() noexcept {
    int named = 0;
    bool is_own = true;
    fixy::for_each_enumerator_text<Lamp>([&](Lamp value, fixy::TextView name) noexcept {
        is_own = is_own && fixy::enum_name_text(value) == name;
        ++named;
    });
    return is_own && named == 5;
}
static_assert(lamp_walk_names_each_value());

// The composite enumerator's value names its two single bits, never itself.
[[nodiscard]] consteval bool magenta_spells_red_and_blue() noexcept {
    char buf[32] = {};
    auto n = fr::bits_to_string<Lamp>(static_cast<LampWord>(Lamp::Magenta), buf, sizeof(buf));
    return std::string_view{buf} == "Red|Blue" && n == std::string_view{"Red|Blue"}.size();
}
static_assert(magenta_spells_red_and_blue());

// An unscoped enum converts to its integer on its own, so the typed walks
// refuse it by the ScopedEnum constraint.  It has an underlying type, so
// the refusal is the constraint's and not a failed underlying_type_t.
enum LegacyLamp : std::uint8_t {
    LegacyRed = 0x01,
    LegacyBlue = 0x04,
};

template <typename E>
concept RendersBits =
    requires(char* out, std::size_t cap) { fr::bits_to_string<E>(std::underlying_type_t<E>{}, out, cap); };
template <typename E>
concept WalksEnumerators = requires { fr::for_each_enumerator_value<E>([](E) noexcept {}); };

static_assert(RendersBits<Lamp> && !RendersBits<LegacyLamp>);
static_assert(WalksEnumerators<Lamp> && !WalksEnumerators<LegacyLamp>);

// Two distinct types take distinct ids, and two spellings of one type take
// one id.
using test_reflect_types::Alpha;
using test_reflect_types::Beta;
using AlphaAlias = Alpha;

static_assert(fr::stable_type_id(^^test_reflect_types::Alpha) != fr::stable_type_id(^^test_reflect_types::Beta));
static_assert(fr::stable_type_id(^^test_reflect_types::Alpha) == fr::stable_type_id(^^AlphaAlias));
static_assert(fr::stable_type_id(^^int) == fr::stable_type_id(^^signed int));

static_assert(fr::combine_ids(1, 2) != fr::combine_ids(2, 1));

// The mixer is the Murmur3 finalizer, a bijection on uint64_t with
// f(0) equal to 0. Every witness below rests on that.
static_assert(dc::is_non_zero(fr::fmix64(1)));
static_assert(dc::is_non_zero(fr::fmix64(0xDEADBEEFCAFEBABEULL)));
static_assert(dc::is_non_zero(fr::fmix64(0x9E3779B97F4A7C15ULL)));
static_assert(dc::is_non_zero(fr::fmix64(0xFFFFFFFFFFFFFFFFULL)));
static_assert(dc::is_non_zero(fr::fmix64(42)));
static_assert(dc::is_non_zero(fr::fmix64(0xDEADBEEFULL)));
static_assert(fr::fmix64(0) == 0);

[[nodiscard]] constexpr std::uint64_t make_non_zero_hash(std::uint64_t seed) noexcept {
    CRUCIBLE_PRE(dc::is_non_zero(seed));
    const std::uint64_t h = fr::fmix64(seed);
    CRUCIBLE_POST(h, dc::is_non_zero(h));
    return h;
}

static_assert(make_non_zero_hash(1) != 0);
static_assert(make_non_zero_hash(0xDEADBEEFCAFEBABEULL) != 0);
static_assert(make_non_zero_hash(0x9E3779B97F4A7C15ULL) != 0);
static_assert(make_non_zero_hash(0xFFFFFFFFFFFFFFFFULL) != 0);

// The flag enum of the two run-time bodies below, with the shape of the
// flag enums in the check files of EnumName.h and Enumerate.h: four
// single-bit enumerators, one composite and one zero enumerator.  The
// check files hold the static_assert walls, and these bodies run the same
// helpers at run time.
enum class TestFlags : std::uint8_t {
    Alpha = 0x01,
    Beta = 0x02,
    Gamma = 0x04,
    Delta = 0x08,
    AlphaBeta = 0x03,
    None = 0x00,
};

using TF = TestFlags;
using U = std::underlying_type_t<TF>;

// The word that a Bits<TF>{flags...} held: the enumerators' values ORed.
template <typename... Flags>
    requires(std::is_same_v<Flags, TF> && ...)
[[nodiscard]] constexpr U mask_of(Flags... flags) noexcept {
    return static_cast<U>((U{0} | ... | static_cast<U>(flags)));
}

void enumerate_runs_at_run_time() {
    using namespace ::foundation::reflect;
    char buf[64] = {};

    U empty = 0;
    CRUCIBLE_TEST_ASSERT(kTest, bits_to_string<TF>(empty, buf, sizeof(buf)) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, buf[0] == '\0');

    U a = mask_of(TF::Alpha);
    auto na = bits_to_string<TF>(a, buf, sizeof(buf));
    CRUCIBLE_TEST_ASSERT(kTest, na == 5);
    CRUCIBLE_TEST_ASSERT(kTest, std::string_view{buf} == "Alpha");

    U abc = mask_of(TF::Alpha, TF::Beta, TF::Gamma);
    auto nabc = bits_to_string<TF>(abc, buf, sizeof(buf));
    CRUCIBLE_TEST_ASSERT(kTest, std::string_view{buf} == "Alpha|Beta|Gamma");
    CRUCIBLE_TEST_ASSERT(kTest, nabc == std::string_view{"Alpha|Beta|Gamma"}.size());

    U ab = mask_of(TF::Alpha, TF::Beta);
    auto nab = bits_to_string<TF>(ab, buf, sizeof(buf));
    CRUCIBLE_TEST_ASSERT(kTest, std::string_view{buf} == "Alpha|Beta");
    CRUCIBLE_TEST_ASSERT(kTest, nab == 10);

    char small[8] = {};
    auto nt = bits_to_string<TF>(ab, small, sizeof(small));
    CRUCIBLE_TEST_ASSERT(kTest, nt == 10);
    CRUCIBLE_TEST_ASSERT(kTest, std::string_view{small} == "Alpha|B");
    CRUCIBLE_TEST_ASSERT(kTest, small[7] == '\0');

    auto np = bits_to_string<TF>(abc, nullptr, 0);
    CRUCIBLE_TEST_ASSERT(kTest, np == std::string_view{"Alpha|Beta|Gamma"}.size());

    {
        char tight[11] = {};
        auto nfit = bits_to_string<TF>(mask_of(TF::Alpha, TF::Beta), tight, sizeof(tight));
        CRUCIBLE_TEST_ASSERT(kTest, nfit == 10);
        CRUCIBLE_TEST_ASSERT(kTest, std::string_view{tight} == "Alpha|Beta");
        CRUCIBLE_TEST_ASSERT(kTest, tight[10] == '\0');
    }
    {
        char short_buf[10] = {};
        auto nshort = bits_to_string<TF>(mask_of(TF::Alpha, TF::Beta), short_buf, sizeof(short_buf));
        CRUCIBLE_TEST_ASSERT(kTest, nshort == 10);
        CRUCIBLE_TEST_ASSERT(kTest, std::string_view{short_buf} == "Alpha|Bet");
        CRUCIBLE_TEST_ASSERT(kTest, short_buf[9] == '\0');
    }
}

// True when an enumerator holds the value and its identifier is the text.
[[nodiscard]] bool is_named(TF value, fixy::TextView expected) noexcept {
    return fixy::enumerator_name_text(value).match(
        [expected](fixy::TextView name) noexcept { return name == expected; }, [] noexcept { return false; });
}

void enum_name_runs_at_run_time() {
    using namespace ::foundation::reflect;
    CRUCIBLE_TEST_ASSERT(kTest, is_named(TF::None, "None"));
    CRUCIBLE_TEST_ASSERT(kTest, is_named(TF::Alpha, "Alpha"));
    CRUCIBLE_TEST_ASSERT(kTest, is_named(TF::Delta, "Delta"));
    CRUCIBLE_TEST_ASSERT(kTest, is_named(TF::AlphaBeta, "AlphaBeta"));

    auto fancy = static_cast<TF>(static_cast<std::uint8_t>(TF::Alpha) | static_cast<std::uint8_t>(TF::Delta));
    CRUCIBLE_TEST_ASSERT(kTest, fixy::enumerator_name_text(fancy).is_none());

    // enum_name_text runs under runtime semantics here, with the sentinel
    // read from static storage.
    CRUCIBLE_TEST_ASSERT(kTest, fixy::enum_name_text(fancy) == "<unknown TestFlags>");
    CRUCIBLE_TEST_ASSERT(kTest, fixy::enum_name_text(TF::Gamma) == "Gamma");
    CRUCIBLE_TEST_ASSERT(kTest, enum_count<TF> == 6);

    int counter = 0;
    for_each_enumerator_value<TF>([&](TF) noexcept { ++counter; });
    CRUCIBLE_TEST_ASSERT(kTest, counter == 6);

    int single_bit_counter = 0;
    for_each_single_bit_enumerator_value<TF>([&](TF) noexcept { ++single_bit_counter; });
    CRUCIBLE_TEST_ASSERT(kTest, single_bit_counter == 4);

    int named_counter = 0;
    fixy::for_each_enumerator_text<TF>([&](TF value, fixy::TextView name) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, fixy::enum_name_text(value) == name);
        ++named_counter;
    });
    CRUCIBLE_TEST_ASSERT(kTest, named_counter == 6);
}

void stable_name_runs_at_run_time() noexcept {
    using namespace ::foundation::reflect;
    volatile std::uint64_t sink = 0;
    sink ^= stable_type_id(^^int);
    sink ^= stable_type_id(^^float);
    sink ^= stable_type_id(^^double);
    sink ^= stable_type_id(^^void);
    sink ^= stable_type_id(^^unsigned char);
    sink ^= stable_type_id(^^long);
    sink ^= stable_type_id(^^short);
    (void)sink;

    constexpr std::size_t int_name_size = stable_name(^^int).size();
    constexpr std::size_t float_name_size = stable_name(^^float).size();
    constexpr std::size_t void_name_size = stable_name(^^void).size();
    volatile std::size_t name_sink = 0;
    name_sink ^= int_name_size;
    name_sink ^= float_name_size;
    name_sink ^= void_name_size;
    (void)name_sink;

    using sorted2 = canonicalize_pack_t<int, float>;
    using sorted2b = canonicalize_pack_t<float, int>;
    bool const same = std::is_same_v<sorted2, sorted2b>;
    volatile bool sink_b = same;
    (void)sink_b;

    volatile std::uint64_t fid_sink = stable_function_id(^^function_key<+[](int) noexcept -> int { return 0; }>);
    (void)fid_sink;
}

}  // namespace

int main() {
    enumerate_runs_at_run_time();
    enum_name_runs_at_run_time();
    stable_name_runs_at_run_time();

    int volatile sink = 0;

    // The enumerate helpers over the local enum, with the mask routed
    // through a volatile so that the call runs at runtime.
    {
        LampWord volatile word_v = static_cast<LampWord>(Lamp::Magenta);
        char buf[32] = {};
        auto n = fr::bits_to_string<Lamp>(static_cast<LampWord>(word_v), buf, sizeof(buf));
        if (std::string_view{buf} != "Red|Blue" || n != std::string_view{"Red|Blue"}.size()) {
            std::fprintf(stderr, "test_reflect: bits_to_string<Lamp>(Magenta) gave \"%s\" (%zu)\n", buf, n);
            return 1;
        }
        Lamp volatile lamp_v = Lamp::Green;
        bool const is_green_found =
            fixy::enumerator_name_text(static_cast<Lamp>(lamp_v))
                .match([](fixy::TextView name) noexcept { return name == "Green"; }, [] noexcept { return false; });
        if (!is_green_found) {
            ::fixy::report(::fixy::Sink::Err, "test_reflect: enumerator_name(Green) is wrong\n");
            return 1;
        }
        if (fixy::enum_name_text(static_cast<Lamp>(lamp_v)) != "Green") {
            ::fixy::report(::fixy::Sink::Err, "test_reflect: enum_name(Green) is wrong\n");
            return 1;
        }
        Lamp volatile bad_v = static_cast<Lamp>(0x06);
        if (fixy::enum_name_text(static_cast<Lamp>(bad_v)) != "<unknown Lamp>") {
            ::fixy::report(::fixy::Sink::Err, "test_reflect: enum_name(0x06) is not the sentinel\n");
            return 1;
        }
        int counter = 0;
        fr::for_each_enumerator_value<Lamp>([&](Lamp) noexcept { ++counter; });
        int single_bit_counter = 0;
        fr::for_each_single_bit_enumerator_value<Lamp>([&](Lamp) noexcept { ++single_bit_counter; });
        if (counter != 5 || single_bit_counter != 3) {
            ::fixy::report(::fixy::Sink::Err, "test_reflect: enumerator counts {}/{}, expected 5/3\n", counter,
                           single_bit_counter);
            return 1;
        }
        sink += counter + single_bit_counter;
    }

    // The mixer maps a non-zero seed to a non-zero hash and zero to zero,
    // at runtime through volatile operands.
    {
        volatile std::uint64_t seed_nz = 0xDEADBEEFCAFEBABEULL;
        const std::uint64_t mix_nz = fr::fmix64(static_cast<std::uint64_t>(seed_nz));
        if (!dc::is_non_zero(mix_nz)) {
            ::fixy::report(::fixy::Sink::Err, "test_reflect: fmix64 mapped a non-zero seed to zero\n");
            return 1;
        }
        volatile std::uint64_t zero_seed = 0;
        const std::uint64_t mix_of_zero = fr::fmix64(static_cast<std::uint64_t>(zero_seed));
        if (mix_of_zero != 0) {
            ::fixy::report(::fixy::Sink::Err, "test_reflect: fmix64(0) returned non-zero — bijection "
                                              "theorem violated\n");
            return 1;
        }
        sink += static_cast<int>(mix_nz != 0) - static_cast<int>(mix_of_zero != 0);
        sink += static_cast<int>(make_non_zero_hash(static_cast<std::uint64_t>(seed_nz)) != 0);
    }

    // combine_ids order sensitivity, at runtime through volatile operands.
    {
        volatile std::uint64_t lhs_v = 1;
        volatile std::uint64_t rhs_v = 2;
        const std::uint64_t forward =
            fr::combine_ids(static_cast<std::uint64_t>(lhs_v), static_cast<std::uint64_t>(rhs_v));
        const std::uint64_t reverse =
            fr::combine_ids(static_cast<std::uint64_t>(rhs_v), static_cast<std::uint64_t>(lhs_v));
        if (forward == reverse) {
            ::fixy::report(::fixy::Sink::Err, "test_reflect: combine_ids(1, 2) == combine_ids(2, 1)\n");
            return 1;
        }
        sink += static_cast<int>(forward != reverse);
    }

    if (sink == 0) {
        ::fixy::report(::fixy::Sink::Err, "test_reflect: sink unexpectedly zero\n");
        return 1;
    }
    return 0;
}
