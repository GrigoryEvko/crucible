// Sentinel TU for fixy/Tagged.h: the tag is phantom and collapses to
// sizeof(T), the wrapper has one door plus the documented slot-array
// door, retag moves along an admitted edge and nowhere else, and every
// property of the catalog is read out of the admitted_retags namespace
// rather than restated per edge.

#include <fixy/Tagged.h>

#include <fixy/Qtt.h>
#include <foundation/algebra/GradedTrait.h>
#include <foundation/diag/FailClosed.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

namespace fa = ::foundation::algebra;
namespace ffc = ::foundation::fail_closed;
namespace tags = ::fixy::tags;
namespace source = ::fixy::tags::source;
namespace trust = ::fixy::tags::trust;
namespace access = ::fixy::tags::access;
namespace version = ::fixy::tags::version;
namespace vessel_trust = ::fixy::tags::vessel_trust;
using ::fixy::mint_tagged;
using ::fixy::RetagAllowed;
using ::fixy::Tagged;

struct VerificationTag {};

// A keyed tag of the test: the check of the door of the test earns it from
// FromPytorch.  Only the door writes the key.  The key names its door as a
// class, so the key names no Tagged before the key is complete.
class TestLadderKey;
struct TestLadderChecked {
    using retag_key = TestLadderKey;
    using earned_from = vessel_trust::FromPytorch;
};
class TestLadderKey {
    constexpr TestLadderKey() noexcept = default;
    friend struct TestLadderDoor;

public:
    TestLadderKey(const TestLadderKey&) = delete("a key cannot copy");
    TestLadderKey(TestLadderKey&&) = delete("a key cannot move");
    TestLadderKey& operator=(const TestLadderKey&) = delete("a key cannot copy");
    TestLadderKey& operator=(TestLadderKey&&) = delete("a key cannot move");
    ~TestLadderKey() = default;
};

// The door of the test: a value of at most 64 passes the check.
struct TestLadderDoor {
    [[nodiscard]] static constexpr ::fixy::Option<Tagged<int, TestLadderChecked>>
    check(Tagged<int, vessel_trust::FromPytorch>&& raw) noexcept {
        if (raw.value() > 64) return ::fixy::none;
        return ::fixy::Option<Tagged<int, TestLadderChecked>>::some(
            ::fixy::retag<TestLadderChecked>(std::move(raw), TestLadderKey{}));
    }
};

static_assert(::fixy::KeyedTag<TestLadderChecked> && !::fixy::MintableTag<TestLadderChecked>);
static_assert(!RetagAllowed<vessel_trust::FromPytorch, TestLadderChecked>);
static_assert(!::fixy::KeyedTagDropsToValue<TestLadderChecked>);

// ── The validator door ──────────────────────────────────────────────

// The refusal of a check of the test.
enum class OverLimit : std::uint8_t {
    above_limit,
};

// The limit of a check with a context: a strict limit of 10, or a lax limit
// of 100.
enum class LimitMode : std::uint8_t {
    strict,
    lax,
};

// A validator of the test: a value of at most 100 passes, under Sanitized.
struct AtMostHundred {
    using earned_tag = source::Sanitized;
    [[nodiscard]] static constexpr ::fixy::Result<int, OverLimit> check(int value) noexcept {
        if (value > 100) return ::fixy::err(OverLimit::above_limit);
        return value;
    }
};

// A validator with a context: a value passes when it is at most the limit of
// the mode.
struct AtMostLimit {
    using earned_tag = source::Sanitized;
    [[nodiscard]] static constexpr ::fixy::Result<int, OverLimit> check(int value, LimitMode mode) noexcept {
        if (value > (mode == LimitMode::strict ? 10 : 100)) return ::fixy::err(OverLimit::above_limit);
        return value;
    }
};

// A validator of a text: a text with a character passes.  The admitted value
// is a view of the text, so the result of the door holds a borrow.
struct NonEmptyText {
    using earned_tag = source::Sanitized;
    [[nodiscard]] static constexpr ::fixy::Result<::fixy::TextView, OverLimit> check(::fixy::TextView text) noexcept {
        if (text.size() == 0) return ::fixy::err(OverLimit::above_limit);
        return text;
    }
};

// A validator whose check admits each payload: it gives the double of the
// value, under IntegrityVerified.
struct Doubled {
    using earned_tag = source::IntegrityVerified;
    [[nodiscard]] static constexpr int check(int value) noexcept { return value * 2; }
};

// Three classes that are no validator of an External int, each for one
// reason: a check that can throw, a check that takes the payload as a mutable
// lvalue, and an earned tag that names a source.
struct ThrowingCheck {
    using earned_tag = source::Sanitized;
    [[nodiscard]] static int check(int value) { return value; }
};
struct LvalueCheck {
    using earned_tag = source::Sanitized;
    [[nodiscard]] static int check(int& value) noexcept { return value; }
};
struct EarnsSource {
    using earned_tag = source::FromUser;
    [[nodiscard]] static constexpr int check(int value) noexcept { return value; }
};

static_assert(::fixy::ValidatorOf<AtMostHundred, int> && ::fixy::ValidatorOf<AtMostLimit, int, LimitMode>
              && ::fixy::ValidatorOf<Doubled, int>);
static_assert(!::fixy::ValidatorOf<ThrowingCheck, int> && !::fixy::ValidatorOf<LvalueCheck, int>
                  && !::fixy::ValidatorOf<AtMostLimit, int>,
              "a check that can throw, a check of a mutable lvalue and a missing context are no validator");
static_assert(::fixy::ValidatorEarnsFrom<AtMostHundred, source::External>
                  && ::fixy::ValidatorEarnsFrom<AtMostHundred, source::FromUser>
                  && ::fixy::ValidatorEarnsFrom<Doubled, source::External>,
              "a validator opens each tag from which an edge enters its earned tag");
static_assert(::fixy::ValidatorEarnsFrom<AtMostHundred, source::Sanitized>,
              "a validator checks again a value under its own earned tag");
static_assert(!::fixy::ValidatorEarnsFrom<AtMostHundred, source::FromInternal>
                  && !::fixy::ValidatorEarnsFrom<Doubled, source::FromUser>
                  && !::fixy::ValidatorEarnsFrom<EarnsSource, source::External>,
              "no edge and a tag that is not earned give no validator");

// The door takes the value by move and nothing else.
template <typename V, typename W>
concept ValidatesLvalue = requires(W& raw) { ::fixy::validate<V>(raw); };
template <typename V, typename W>
concept ValidatesRvalue = requires(W&& raw) { ::fixy::validate<V>(std::move(raw)); };
static_assert(!ValidatesLvalue<AtMostHundred, Tagged<int, source::External>>);
static_assert(ValidatesRvalue<AtMostHundred, Tagged<int, source::External>>);
static_assert(!ValidatesRvalue<AtMostHundred, Tagged<int, source::FromInternal>>);

// The door gives a Result of a Tagged for a check that gives a Result, and a
// Tagged for a check that admits each payload.
static_assert(std::is_same_v<decltype(::fixy::validate<AtMostHundred>(mint_tagged<source::External>(1))),
                             ::fixy::Result<Tagged<int, source::Sanitized>, OverLimit>>);
static_assert(std::is_same_v<decltype(::fixy::validate<Doubled>(mint_tagged<source::External>(1))),
                             Tagged<int, source::IntegrityVerified>>);

// The door in a constant expression: an admitted value, a refused value, a
// context and a check that admits each payload.
constexpr bool admits_in_bound =
    ::fixy::validate<AtMostHundred>(mint_tagged<source::External>(42))
        .match([](Tagged<int, source::Sanitized> admitted) noexcept { return admitted.value() == 42; },
               [](OverLimit) noexcept { return false; });
static_assert(admits_in_bound);
constexpr bool refuses_past_bound = ::fixy::validate<AtMostHundred>(mint_tagged<source::External>(142)).is_err();
static_assert(refuses_past_bound);
constexpr bool context_decides =
    ::fixy::validate<AtMostLimit>(mint_tagged<source::External>(42), LimitMode::strict).is_err()
    && ::fixy::validate<AtMostLimit>(mint_tagged<source::External>(42), LimitMode::lax).is_ok();
static_assert(context_decides);
static_assert(::fixy::validate<Doubled>(mint_tagged<source::External>(21)).value() == 42);

// An admitted value that holds a borrow leaves the door through the named
// Result of the check, as a copy of the view.
static_assert(
    std::is_same_v<decltype(::fixy::validate<NonEmptyText>(mint_tagged<source::External>(::fixy::TextView{"ab"}))),
                   ::fixy::Result<Tagged<::fixy::TextView, source::Sanitized>, OverLimit>>);
constexpr bool admits_a_view = [] {
    const auto checked = ::fixy::validate<NonEmptyText>(mint_tagged<source::External>(::fixy::TextView{"ab"}));
    return checked.match([](Tagged<::fixy::TextView, source::Sanitized> text) noexcept { return text.value().size(); },
                         [](OverLimit) noexcept { return std::size_t{0}; })
        == 2;
}();
static_assert(admits_a_view);
static_assert(::fixy::validate<NonEmptyText>(mint_tagged<source::External>(::fixy::TextView{})).is_err());

struct Config {
    int const port;
};

// Regime 1: the grade is empty and collapses under EBO.
static_assert(sizeof(Tagged<int, VerificationTag>) == sizeof(int));
static_assert(sizeof(Tagged<long, VerificationTag>) == sizeof(long));
static_assert(sizeof(Tagged<Config, source::Sanitized>) == sizeof(Config),
              "Tagged<T, Tag> must be zero-cost in layout");
static_assert(sizeof(Tagged<int, source::X86Pinned>) == sizeof(int),
              "ArchPinned<Arch> must EBO-collapse in Tagged. The tag is phantom and carries no storage.");
static_assert(alignof(Tagged<Config, source::Sanitized>) == alignof(Config));

// Two regime-1 wrappers stacked collapse to the payload.  The collapse
// is the untracked build's: fixy/Qtt.h's consume tracker puts one byte
// of state inside Linear on purpose, and Tagged still adds none.
using TaggedLinear = Tagged<::fixy::Linear<int>, VerificationTag>;
static_assert(::fixy::qtt_consume_tracked || sizeof(TaggedLinear) == sizeof(int));
static_assert(sizeof(TaggedLinear) == sizeof(::fixy::Linear<int>));
static_assert(!std::is_copy_constructible_v<TaggedLinear>,
              "Tagged<Linear<T>, Tag> must preserve Linear's move-only discipline");
static_assert(std::is_move_constructible_v<TaggedLinear>);

// The diagnostic surface agrees with the substrate.
static_assert(fa::GradedWrapper<Tagged<int, VerificationTag>>);
static_assert(fa::is_graded_wrapper_v<Tagged<int, VerificationTag>>);
static_assert(fa::GradedWrapper<TaggedLinear>);
static_assert(!std::is_void_v<typename Tagged<int, VerificationTag>::graded_type>);
static_assert(::fixy::ends_with(Tagged<int, VerificationTag>::value_type_name(), "int"));
static_assert(::fixy::ends_with(Tagged<int, VerificationTag>::lattice_name(), "VerificationTag"));
static_assert(Tagged<int, VerificationTag>::value_type_name()
              == Tagged<int, VerificationTag>::graded_type::value_type_name());
static_assert(Tagged<int, VerificationTag>::lattice_name()
              == Tagged<int, VerificationTag>::graded_type::lattice_name());
static_assert(Tagged<int, VerificationTag>::modality == fa::ModalityKind::RelativeMonad);
static_assert(std::is_same_v<Tagged<int, VerificationTag>::lattice_type, fa::lattices::TrustLattice<VerificationTag>>);
static_assert(std::is_same_v<Tagged<int, VerificationTag>::value_type, int>);
static_assert(std::is_same_v<Tagged<int, VerificationTag>::tag_type, VerificationTag>);

// One door: the value constructor is private, so only the mint and
// retag construct a non-default value.  Copy and move stay defaulted:
// provenance is a fact about the value, and a copy carries the fact.
static_assert(!std::is_constructible_v<Tagged<int, source::Sanitized>, int>);
static_assert(!std::is_constructible_v<Tagged<Config, source::Sanitized>, Config>);
static_assert(std::is_copy_constructible_v<Tagged<int, source::Sanitized>>);
static_assert(std::is_nothrow_move_constructible_v<Tagged<int, source::Sanitized>>);

// The second door: an array of slots starts empty, so the default
// constructor exists exactly when T has one.
struct NoDefault {
    explicit NoDefault(int) {}
};
static_assert(std::is_default_constructible_v<Tagged<int, source::RegionOps>>);
static_assert(!std::is_default_constructible_v<Tagged<NoDefault, source::RegionOps>>);

// retag and into take an rvalue and nothing else.
template <typename W>
concept RetagsLvalue = requires(W& w) { w.template retag<source::Sanitized>(); };
template <typename W>
concept RetagsConstRvalue = requires(W const& w) { std::move(w).template retag<source::Sanitized>(); };
template <typename W>
concept RetagsRvalue = requires(W&& w) { std::move(w).template retag<source::Sanitized>(); };
template <typename W>
concept IntoLvalue = requires(W& w) { w.into(); };
template <typename W>
concept IntoRvalue = requires(W&& w) { std::move(w).into(); };

static_assert(!RetagsLvalue<Tagged<int, source::FromUser>>);
static_assert(!RetagsConstRvalue<Tagged<int, source::FromUser>>);
static_assert(RetagsRvalue<Tagged<int, source::FromUser>>);
static_assert(!IntoLvalue<Tagged<int, source::FromUser>>);
static_assert(IntoRvalue<Tagged<int, source::FromUser>>);

// A tag that only a validator opens gives no read, no compare and no retag
// out of the tag.  The identity retag moves the value and reads none of it.
// validate is its one door.
template <typename W>
concept ReadsValue = requires(W const& w) { w.value(); };
template <typename W>
concept Compares = requires(W const& w) { w == w; };
template <typename W>
concept RetagsToItself = requires(W&& w) { std::move(w).template retag<typename W::tag_type>(); };
template <typename W>
concept FreeRetags = requires(W&& w) { ::fixy::retag<source::Sanitized>(std::move(w)); };
static_assert(::fixy::ValidatorOnlyTag<source::External> && !::fixy::ValidatorOnlyTag<source::FromUser>
              && !::fixy::ValidatorOnlyTag<trust::External>);
static_assert(!ReadsValue<Tagged<int, source::External>> && !IntoRvalue<Tagged<int, source::External>>
              && !Compares<Tagged<int, source::External>> && !RetagsRvalue<Tagged<int, source::External>>
              && !FreeRetags<Tagged<int, source::External>>);
static_assert(ReadsValue<Tagged<int, source::FromUser>> && Compares<Tagged<int, source::FromUser>>
              && FreeRetags<Tagged<int, source::FromUser>>);
static_assert(RetagsToItself<Tagged<int, source::External>>);
static_assert(RetagAllowed<source::External, source::Sanitized>
                  && !::fixy::RetagOpens<source::External, source::Sanitized>,
              "the catalog keeps the edge, and only a validator crosses it");
static_assert(std::is_copy_constructible_v<Tagged<int, source::External>>,
              "a copy moves no byte to a reader, so a value from outside still copies");

// There is no value_mut(): a mutable reference would let a Sanitized
// tag wrap a value nobody sanitized.
template <typename W>
concept ExposesValueMut = requires(W& w) { w.value_mut(); };
static_assert(!ExposesValueMut<Tagged<int, source::Sanitized>>);

// The mint and both retag doors are usable in a constant expression.
constexpr int minted = mint_tagged<source::FromUser>(7).value();
static_assert(minted == 7);
constexpr int retagged_by_member = std::move(mint_tagged<source::FromUser>(8)).retag<source::Sanitized>().value();
static_assert(retagged_by_member == 8);
constexpr int retagged_by_free = ::fixy::retag<source::Sanitized>(mint_tagged<source::FromUser>(9)).value();
static_assert(retagged_by_free == 9);
constexpr int extracted = std::move(mint_tagged<source::FromUser>(10)).into();
static_assert(extracted == 10);

// Identity is admitted unconditionally; the sentinel pair never is.
static_assert(RetagAllowed<source::FromUser, source::FromUser>);
static_assert(RetagAllowed<source::X86Pinned, source::X86Pinned>);
static_assert(::fixy::retag_policy<source::FromUser, source::FromUser>::allowed);
static_assert(!RetagAllowed<::fixy::detail::retag_sentinel::NeverFrom, ::fixy::detail::retag_sentinel::NeverTo>);
static_assert(
    !::fixy::retag_policy<::fixy::detail::retag_sentinel::NeverFrom, ::fixy::detail::retag_sentinel::NeverTo>::allowed);

// The trust ratchet: Verified -> Unverified stays rejected.  Admitting it
// would defeat the verification-status monotonicity contract.
static_assert(!RetagAllowed<trust::Verified, trust::Unverified>);

// Cross-axis transitions stay rejected: laundering across orthogonal
// axes is never safe.
static_assert(!RetagAllowed<source::External, trust::Verified>);
static_assert(!RetagAllowed<source::FromUser, access::WriteOnce>);

// The path lanes: each external lane sanitizes, no lane re-introduces
// taint, no lane cross-narrows, and External does not back-fill a
// narrower provenance.  CipherPath has no edge at all.
static_assert(RetagAllowed<source::FromUserPath, source::Sanitized>);
static_assert(RetagAllowed<source::FromEnvPath, source::Sanitized>);
static_assert(RetagAllowed<source::FromConfigPath, source::Sanitized>);
static_assert(!RetagAllowed<source::Sanitized, source::FromUserPath>);
static_assert(!RetagAllowed<source::FromUserPath, source::FromEnvPath>);
static_assert(!RetagAllowed<source::External, source::FromUserPath>);
static_assert(!RetagAllowed<source::FromUserPath, source::External>);
static_assert(!ffc::has_edge_from(^^tags::admitted_retags, ^^source::CipherPath));
static_assert(!ffc::has_edge_to(^^tags::admitted_retags, ^^source::CipherPath));

// The architecture pins: Portable weakens into a concrete trunk, a
// concrete trunk never widens back or relabels.
static_assert(RetagAllowed<source::PortablePinned, source::X86Pinned>);
static_assert(RetagAllowed<source::PortablePinned, source::ArmPinned>);
static_assert(!RetagAllowed<source::X86Pinned, source::PortablePinned>);
static_assert(!RetagAllowed<source::X86Pinned, source::ArmPinned>);
static_assert(!RetagAllowed<source::ArmPinned, source::X86Pinned>);

// The vessel boundary tag has no edge: the tag that the trust ladder earns
// from it is a keyed tag beside the door of the ladder.
static_assert(!ffc::has_edge_from(^^tags::admitted_retags, ^^vessel_trust::FromPytorch));

// ── The catalog, read out of the namespace ──────────────────────────
//
// The header pins the count.  This TU derives everything else from the
// namespace: every edge is admitted, no edge has its inverse, no edge
// crosses a family, and every edge actually moves a value.

static_assert(::fixy::admitted_retag_count == ffc::edge_count<^^tags::admitted_retags>());
static_assert(ffc::every_edge_is_admitted<^^tags::admitted_retags>());
static_assert(ffc::is_antisymmetric<^^tags::admitted_retags>());
static_assert(ffc::is_intra_namespace<^^tags::admitted_retags>());

// The pin in the header is against the edges of the three families the
// catalog spans; the split by family is derived here so a review of
// the count can see where an edge landed.
[[nodiscard]] consteval std::size_t edges_in_family(std::meta::info family) noexcept {
    std::size_t count = 0;
    for (const auto m : std::meta::members_of(^^tags::admitted_retags, std::meta::access_context::unchecked())) {
        if (ffc::is_edge(m) && ffc::family_of(ffc::ends_of(m).from) == family) ++count;
    }
    return count;
}

// A namespace alias reflects as the alias, so the families are named
// through the namespace itself.
static_assert(edges_in_family(^^::fixy::tags::trust) == 5);
static_assert(edges_in_family(^^::fixy::tags::source) == 16);
static_assert(edges_in_family(^^::fixy::tags::vessel_trust) == 0);
static_assert(edges_in_family(^^::fixy::tags::trust) + edges_in_family(^^::fixy::tags::source)
              == ::fixy::admitted_retag_count);

// The source of the first edge in the catalog that enters Tag from a
// different tag.  Complexity: linear in the size of the catalog.
[[nodiscard]] consteval std::meta::info entering_source(std::meta::info tag) {
    for (const std::meta::info member :
         std::meta::members_of(^^tags::admitted_retags, std::meta::access_context::unchecked())) {
        if (!ffc::is_edge(member)) continue;
        const auto ends = ffc::ends_of(member);
        if (ends.to == tag && ends.from != tag) return ends.from;
    }
    return ^^void;
}

// A validator of the walk below: it admits each int and earns To.
template <typename To>
struct PassesEach {
    using earned_tag = To;
    [[nodiscard]] static constexpr int check(int value) noexcept { return value; }
};

// The value under To of a value under From, along the edge from From to To:
// through the check of a validator when From is a tag that only a validator
// opens, and through the member retag otherwise.
template <typename To, typename From>
[[nodiscard]] constexpr Tagged<int, To> cross(Tagged<int, From>&& from) {
    if constexpr (::fixy::ValidatorOnlyTag<From>) {
        return ::fixy::validate<PassesEach<To>>(std::move(from));
    } else {
        return std::move(from).template retag<To>();
    }
}

// A value under Tag, built the only honest way: minted when the tag is
// mintable, and otherwise moved along an edge that enters it, from a value
// reached the same way.  The catalog is a one-way ratchet, so the walk back
// ends at a mintable tag.
template <typename Tag>
[[nodiscard]] constexpr Tagged<int, Tag> reach(int value) {
    if constexpr (::fixy::MintableTag<Tag>) {
        return mint_tagged<Tag>(value);
    } else {
        using Source = typename[:entering_source(^^Tag):];
        return cross<Tag>(reach<Source>(value));
    }
}

// Every admitted edge moves a value, and the inverse of every edge is
// refused by the concept the doors consult.  An edge out of a tag that only
// a validator opens moves the value through validate, and refuses each
// retag.  Each other edge moves the value through the member door and
// through the free door.  The value under the source of an edge is reached
// through reach(), because an earned source is not mintable.
[[nodiscard]] consteval bool every_edge_moves_a_value() noexcept {
    static constexpr auto members = std::define_static_array(
        std::meta::members_of(^^tags::admitted_retags, std::meta::access_context::unchecked()));
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto m : members) {
        if constexpr (ffc::is_edge(m)) {
            constexpr auto ends = ffc::ends_of(m);
            using From = typename[:ends.from:];
            using To = typename[:ends.to:];
            static_assert(RetagAllowed<From, To>);
            static_assert(!RetagAllowed<To, From>);
            if constexpr (::fixy::ValidatorOnlyTag<From>) {
                static_assert(!::fixy::RetagOpens<From, To>);
                Tagged<int, To> by_validator = ::fixy::validate<PassesEach<To>>(reach<From>(5));
                if (by_validator.value() != 5) return false;
            } else {
                Tagged<int, To> by_member = reach<From>(3).template retag<To>();
                if (by_member.value() != 3) return false;
                Tagged<int, To> by_free = ::fixy::retag<To>(reach<From>(4));
                if (by_free.value() != 4) return false;
            }
        }
    }
#pragma GCC diagnostic pop
    return true;
}

static_assert(every_edge_moves_a_value());

// ── Runtime cells ───────────────────────────────────────────────────

void apply_sanitized(Tagged<Config, source::Sanitized> cfg) { CRUCIBLE_TEST_ASSERT(kTest, cfg.value().port == 8080); }

// A validator of a config from outside: a port of at most 65535 passes.
struct PortInRange {
    using earned_tag = source::Sanitized;
    [[nodiscard]] static constexpr ::fixy::Result<Config, OverLimit> check(Config config) noexcept {
        if (config.port > 65535) return ::fixy::err(OverLimit::above_limit);
        return config;
    }
};

int check_retag_route() {
    Tagged<Config, source::External> raw = mint_tagged<source::External>(Config{8080});
    // Passing raw straight to apply_sanitized does not compile: the tags
    // differ, and External takes no retag, so the validator below is the only
    // route in.
    const bool is_applied = ::fixy::validate<PortInRange>(std::move(raw))
                                .match(
                                    [](Tagged<Config, source::Sanitized> sanitized) noexcept {
                                        apply_sanitized(std::move(sanitized));
                                        return true;
                                    },
                                    [](OverLimit) noexcept { return false; });
    if (!is_applied) return 12;

    // Verified is earned: the factory refuses it, and the discharge edge
    // from Unverified is the one route in.
    Tagged<int, trust::Verified> v = mint_tagged<trust::Unverified>(42).retag<trust::Verified>();
    Tagged<int, access::RO> ro = mint_tagged<access::RO>(99);
    Tagged<int, version::V<3>> vv = mint_tagged<version::V<3>>(7);
    if (v.value() != 42 || ro.value() != 99 || vv.value() != 7) return 10;
    if (version::V<3>::number != 3) return 11;
    return 0;
}

int check_arch_weakening() {
    int probe = 0;
    for (int loop = 0; loop < 3; ++loop)
        probe += loop;  // not foldable to a literal

    Tagged<int, source::PortablePinned> portable = mint_tagged<source::PortablePinned>(probe);
    if (portable.value() != probe) return 20;

    // Portable to x86 is the admitted weakening direction.
    auto x86 = std::move(portable).retag<source::X86Pinned>();
    if (x86.value() != probe) return 21;
    return 0;
}

int check_value_and_into() {
    Tagged<int, VerificationTag> t = mint_tagged<VerificationTag>(99);
    if (t.value() != 99) return 30;
    int v = std::move(t).into();
    if (v != 99) return 31;

    // A copy carries the provenance with the value.
    Tagged<int, VerificationTag> original = mint_tagged<VerificationTag>(5);
    Tagged<int, VerificationTag> copy = original;
    if (copy.value() != original.value()) return 32;
    return 0;
}

int check_slot_array() {
    // The second door: a slot array starts empty, and a slot is filled
    // by assignment from a minted value.
    Tagged<const int*, source::RegionOps> slots[4]{};
    for (const auto& slot : slots)
        if (slot.value() != nullptr) return 40;
    static const int cell = 1;
    slots[2] = mint_tagged<source::RegionOps>(&cell);
    if (slots[2].value() != &cell || slots[3].value() != nullptr) return 41;
    return 0;
}

// The doors the cells above do not walk: the mint overload that names
// the value type, the free-function retag beside the member one, and the
// keyed retag of a door.
int check_remaining_doors() {
    int seed = 7;

    Tagged<int, source::FromUser> deduced = mint_tagged<source::FromUser>(seed * 6);
    if (deduced.value() != 42) return 50;

    // The same value through the overload that names the value type, so
    // a narrowing argument cannot pick the element type of the result.
    auto named = mint_tagged<source::FromUser, int>(seed * 6);
    if (named.value() != 42) return 51;
    static_assert(std::is_same_v<decltype(named), Tagged<int, source::FromUser>>);

    Tagged<int, source::Sanitized> sanitized = std::move(deduced).retag<source::Sanitized>();
    if (std::move(sanitized).into() != 42) return 52;

    // The two trust poles carry the same value; only the tag differs.
    Tagged<long, trust::Verified> verified =
        mint_tagged<trust::Unverified>(static_cast<long>(seed * seed)).retag<trust::Verified>();
    Tagged<long, trust::Unverified> unverified = mint_tagged<trust::Unverified>(static_cast<long>(seed * seed));
    if (verified.value() != unverified.value()) return 53;

    // The keyed retag of a door: a value in the bound passes, and a value
    // past it gets no tag.
    ::fixy::Option<Tagged<int, TestLadderChecked>> checked =
        TestLadderDoor::check(mint_tagged<vessel_trust::FromPytorch>(seed));
    if (!checked.is_some()) return 54;
    if (std::move(checked).expect("the value is in the bound of the check").value() != 7) return 56;
    if (TestLadderDoor::check(mint_tagged<vessel_trust::FromPytorch>(seed * 10)).is_some()) return 57;

    // The free-function door, beside the member one check_arch_weakening
    // walks.
    Tagged<int, source::PortablePinned> portable = mint_tagged<source::PortablePinned>(seed);
    auto x86 = ::fixy::retag<source::X86Pinned>(std::move(portable));
    if (x86.value() != 7) return 55;

    return 0;
}

// The validator door at run time: a value that the program reads at run time
// passes or fails the check, and a refused value gives its reason.
int check_validate_door() {
    int probe = 0;
    for (int loop = 0; loop < 8; ++loop)
        probe += loop;  // not foldable to a literal

    const bool is_admitted =
        ::fixy::validate<AtMostHundred>(mint_tagged<source::External>(probe))
            .match([probe](Tagged<int, source::Sanitized> admitted) noexcept { return admitted.value() == probe; },
                   [](OverLimit) noexcept { return false; });
    if (!is_admitted) return 60;
    const ::fixy::Option<OverLimit> refusal =
        ::fixy::validate<AtMostHundred>(mint_tagged<source::External>(probe * 10)).err();
    if (refusal != ::fixy::some(OverLimit::above_limit)) return 61;
    if (::fixy::validate<AtMostLimit>(mint_tagged<source::FromUser>(probe), LimitMode::strict).is_ok()) return 62;
    if (::fixy::validate<Doubled>(mint_tagged<source::External>(probe)).value() != probe * 2) return 63;
    return 0;
}

}  // namespace

int main() {
    if (int rc = check_validate_door(); rc != 0) return rc;
    if (int rc = check_remaining_doors(); rc != 0) return rc;
    if (int rc = check_retag_route(); rc != 0) return rc;
    if (int rc = check_arch_weakening(); rc != 0) return rc;
    if (int rc = check_value_and_into(); rc != 0) return rc;
    if (int rc = check_slot_array(); rc != 0) return rc;

    return 0;
}
