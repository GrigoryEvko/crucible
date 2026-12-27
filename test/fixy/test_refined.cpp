// Sentinel TU for fixy/Refined.h: the two wrappers collapse to sizeof(T),
// every bare-value constructor is behind its mint, the checked mint runs
// the predicate at consteval and at runtime, the implication relation is
// the admitted namespace and nothing else, and every combinator is driven
// with arguments the compiler cannot fold.

#include <fixy/Refined.h>

#include <fixy/PredicateImplies.h>
#include <foundation/algebra/GradedTrait.h>
#include <foundation/diag/FailClosed.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <span>
#include <string>
#include <type_traits>
#include <utility>

namespace {

namespace fa = ::foundation::algebra;
using ::fixy::Refined;
using ::fixy::SealedRefined;
using ::fixy::check::expect_dies;

// The context of the test, which makes the key of the trusted mints.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

struct TwoWords {
    std::uint64_t lo = 0;
    std::uint64_t hi = 0;
    [[nodiscard]] constexpr bool operator==(TwoWords const&) const noexcept = default;
};

inline constexpr auto lo_set = [](TwoWords const& w) constexpr noexcept { return w.lo != 0; };

// A predicate on a Linear<int>.  It reads the value through peek, the read
// door of the Linear, so a check of it takes no copy of the resource.
struct LinearHoldsPositive final {
    constexpr bool operator()(std::same_as<fixy::Linear<int>> auto const& handle) const noexcept {
        return handle.peek() > 0;
    }
};

inline constexpr LinearHoldsPositive holds_positive{};

// ── Storage regime 1: the grade lives in the type ────────────────────

static_assert(sizeof(Refined<fixy::positive, int>) == sizeof(int));
static_assert(sizeof(Refined<fixy::positive, double>) == sizeof(double));
static_assert(sizeof(Refined<lo_set, TwoWords>) == sizeof(TwoWords));
static_assert(alignof(Refined<lo_set, TwoWords>) == alignof(TwoWords));
static_assert(sizeof(SealedRefined<lo_set, TwoWords>) == sizeof(TwoWords));
static_assert(alignof(SealedRefined<lo_set, TwoWords>) == alignof(TwoWords));

// ── The diagnostic surface agrees with the substrate ─────────────────

static_assert(fa::GradedWrapper<Refined<fixy::positive, int>>);
static_assert(fa::GradedWrapper<SealedRefined<fixy::positive, int>>);
static_assert(fa::is_graded_wrapper_v<Refined<fixy::positive, int>>);
static_assert(Refined<fixy::positive, int>::modality == fa::ModalityKind::Absolute);
static_assert(SealedRefined<fixy::positive, int>::modality == fa::ModalityKind::Absolute);
static_assert(::fixy::ends_with(Refined<fixy::positive, int>::value_type_name(), "int"));
static_assert(Refined<fixy::positive, int>::lattice_name()
              == Refined<fixy::positive, int>::graded_type::lattice_name());
static_assert(SealedRefined<fixy::positive, int>::lattice_name() == Refined<fixy::positive, int>::lattice_name(),
              "sealing changes the wrapper, not the lattice");
static_assert(std::is_same_v<Refined<fixy::positive, int>::lattice_type,
                             fa::lattices::BoolLattice<fixy::refined::predicate_t<fixy::positive>>>);
static_assert(std::is_same_v<Refined<fixy::positive, int>::value_type, int>);

// ── One door ─────────────────────────────────────────────────────────
//
// No public constructor takes a bare value, on either wrapper.  The only
// public constructor with a payload is the proof-carrying transfer from
// a Refined into a SealedRefined.

static_assert(!std::is_constructible_v<Refined<fixy::positive, int>, int>);
static_assert(!std::is_constructible_v<Refined<fixy::positive, int>, int&>);
static_assert(!std::is_default_constructible_v<Refined<fixy::positive, int>>);
static_assert(!std::is_constructible_v<SealedRefined<fixy::positive, int>, int>);
static_assert(!std::is_default_constructible_v<SealedRefined<fixy::positive, int>>);
static_assert(std::is_constructible_v<SealedRefined<fixy::positive, int>, Refined<fixy::positive, int>&&>);
static_assert(!std::is_constructible_v<SealedRefined<fixy::positive, int>, Refined<fixy::positive, int> const&>);
static_assert(!std::is_convertible_v<Refined<fixy::positive, int>, int>);
static_assert(!std::is_convertible_v<int, Refined<fixy::positive, int>>);

// Copy and move preserve the refinement; a move-only payload makes the
// wrapper move-only without disturbing the collapse.
static_assert(std::is_copy_constructible_v<Refined<fixy::positive, int>>);
static_assert(std::is_nothrow_move_constructible_v<Refined<fixy::positive, int>>);
static_assert(std::is_copy_constructible_v<SealedRefined<fixy::positive, int>>);
static_assert(!std::is_copy_constructible_v<fixy::RefinedLinear<fixy::positive, int>>);
static_assert(!std::is_copy_assignable_v<fixy::RefinedLinear<fixy::positive, int>>,
              "a refinement of a value that does not copy does not copy either");
static_assert(std::is_move_constructible_v<fixy::RefinedLinear<fixy::positive, int>>);
static_assert(std::is_move_assignable_v<fixy::RefinedLinear<fixy::positive, int>>);
static_assert(fixy::qtt_consume_tracked || sizeof(fixy::RefinedLinear<fixy::positive, int>) == sizeof(int));

// A move keeps the refinement of the source only when the move of the payload
// leaves the value there.  A payload whose move clears its source gives a
// refinement that does not move, so no source holds a value that the
// predicate refuses.  A move that copies the bytes keeps the move.
class ClearedOnMove {
    std::uint32_t value_ = 0;

public:
    constexpr explicit ClearedOnMove(std::uint32_t value) noexcept : value_{value} {}
    constexpr ClearedOnMove(ClearedOnMove const& other) noexcept = default;
    constexpr ClearedOnMove(ClearedOnMove&& other) noexcept : value_{other.value_} { other.value_ = 0; }
    constexpr ClearedOnMove& operator=(ClearedOnMove const& other) noexcept = default;
    constexpr ClearedOnMove& operator=(ClearedOnMove&& other) noexcept {
        value_ = other.value_;
        other.value_ = 0;
        return *this;
    }
    [[nodiscard]] constexpr std::uint32_t raw() const noexcept { return value_; }
};

inline constexpr auto not_cleared = [](ClearedOnMove const& word) constexpr noexcept { return word.raw() != 0; };

static_assert(!std::is_move_constructible_v<Refined<not_cleared, ClearedOnMove>>);
static_assert(!std::is_move_assignable_v<Refined<not_cleared, ClearedOnMove>>);
static_assert(std::is_copy_constructible_v<Refined<not_cleared, ClearedOnMove>>,
              "a copy of the refined value leaves its source, so the refinement copies");
static_assert(std::is_nothrow_move_constructible_v<Refined<lo_set, TwoWords>>);
static_assert(std::is_nothrow_move_assignable_v<Refined<lo_set, TwoWords>>);

// into takes an rvalue Refined and nothing else, and does not exist on
// the sealed wrapper.
template <typename W>
concept ExtractsLvalue = requires(W& w) { w.into(); };
template <typename W>
concept ExtractsRvalue = requires(W&& w) { std::move(w).into(); };

static_assert(!ExtractsLvalue<Refined<fixy::positive, int>>);
static_assert(ExtractsRvalue<Refined<fixy::positive, int>>);
static_assert(!ExtractsLvalue<SealedRefined<fixy::positive, int>>);
static_assert(!ExtractsRvalue<SealedRefined<fixy::positive, int>>);

// The two refinements are one template with the seal as an argument,
// and the names stay distinct types over it. A parameter that asks for
// one still refuses the other, and neither wrapper grew a byte.
static_assert(std::is_same_v<Refined<fixy::positive, int>, fixy::Refinement<fixy::positive, int, false>>);
static_assert(std::is_same_v<SealedRefined<fixy::positive, int>, fixy::Refinement<fixy::positive, int, true>>);
static_assert(!std::is_same_v<Refined<fixy::positive, int>, SealedRefined<fixy::positive, int>>);
static_assert(!std::is_convertible_v<Refined<fixy::positive, int>, SealedRefined<fixy::positive, int>>);
static_assert(!std::is_convertible_v<SealedRefined<fixy::positive, int>, Refined<fixy::positive, int>>);
static_assert(sizeof(Refined<fixy::positive, int>) == sizeof(int));
static_assert(sizeof(SealedRefined<fixy::positive, int>) == sizeof(int));

// The seal is readable off the type, and the trait is a view of it.
static_assert(!Refined<fixy::positive, int>::is_sealed);
static_assert(SealedRefined<fixy::positive, int>::is_sealed);
static_assert(fixy::refined_is_sealed_v<SealedRefined<fixy::positive, int>>);
static_assert(!fixy::refined_is_sealed_v<Refined<fixy::positive, int>>);

// One reflection query answers for both, through either alias and
// through a reference to one.
static_assert(fixy::is_refined_v<Refined<fixy::positive, int>>);
static_assert(fixy::is_refined_v<SealedRefined<fixy::positive, int>>);
static_assert(fixy::is_refined_v<const SealedRefined<fixy::positive, int>&>);
static_assert(!fixy::is_refined_v<int>);

// Sealing an ordinary refinement is explicit and one-way. There is no
// constructor back.
static_assert(std::is_constructible_v<SealedRefined<fixy::positive, int>, Refined<fixy::positive, int>&&>);
static_assert(!std::is_constructible_v<Refined<fixy::positive, int>, SealedRefined<fixy::positive, int>&&>);
static_assert(!std::is_constructible_v<SealedRefined<fixy::positive, int>, Refined<fixy::positive, int>&>);

// ── The mints in a constant expression ───────────────────────────────

constexpr Refined<fixy::positive, int> minted = fixy::mint_refined<fixy::positive>(7);
static_assert(minted.value() == 7);
static_assert(fixy::mint_refined<fixy::positive, int>(7) == minted);
static_assert(fixy::mint_refined<fixy::positive>(6) < minted);
static_assert((fixy::mint_refined<fixy::positive>(8) <=> minted) == std::strong_ordering::greater);

// The trusted door admits what the predicate refuses, which is its
// whole reason to exist and why it is a separate spelling.
constexpr Refined<fixy::positive, int> taken_on_faith =
    fixy::mint_refined_trusted<fixy::positive>(fixy::mint_trusted_refinement_key(kTest), -1);
static_assert(taken_on_faith.value() == -1);
static_assert(!fixy::positive(taken_on_faith.value()));

constexpr SealedRefined<fixy::positive, int> sealed = fixy::mint_sealed_refined<fixy::positive>(9);
static_assert(sealed.value() == 9);
static_assert(fixy::mint_sealed_refined_trusted<fixy::positive>(fixy::mint_trusted_refinement_key(kTest), 0).value()
              == 0);

// The trusted mint asks nothing of the predicate, so a predicate the
// payload cannot be fed to is still admissible there.
template <auto Pred, typename T>
concept CheckedMintable = requires(T v) { fixy::mint_refined<Pred>(std::move(v)); };
template <auto Pred, typename T>
concept TrustedMintable =
    requires(T v) { fixy::mint_refined_trusted<Pred>(fixy::mint_trusted_refinement_key(kTest), std::move(v)); };

static_assert(CheckedMintable<fixy::positive, int>);
static_assert(!CheckedMintable<fixy::non_null, int>, "non_null takes a pointer; the checked door refuses an int");
static_assert(TrustedMintable<fixy::non_null, int>);

// A predicate that returns nothing fails the convertible-to-bool half
// of the gate.
inline constexpr auto returns_void = [](auto) constexpr noexcept -> void {};
static_assert(!CheckedMintable<returns_void, int>);
static_assert(TrustedMintable<returns_void, int>);

// A size predicate refuses a value with no size, and a refinement does not
// lend the size of the value it holds.  A range predicate refuses a value
// that does not hold its bounds, so an order in one direction is not
// enough.  Each refusal is at the gate of the mint, not in the body of the
// predicate.
struct OnlyAtMost {
    int payload = 0;
    constexpr bool operator<=(int rhs) const noexcept { return payload <= rhs; }
};
struct Unordered {
    int payload = 0;
};
static_assert(std::is_same_v<fixy::MinLength<5, std::span<int>>, Refined<fixy::length_ge<5>, std::span<int>>>);
static_assert(std::is_same_v<fixy::WithinRange<0, 100, int>, Refined<fixy::in_range<0, 100>, int>>);
static_assert(CheckedMintable<fixy::length_ge<5>, std::span<int>>);
static_assert(!CheckedMintable<fixy::length_ge<5>, int>);
static_assert(!CheckedMintable<fixy::length_ge<5>, fixy::NonEmptyView<int>>);
static_assert(CheckedMintable<fixy::exact_size<3>, std::array<int, 3>>);
static_assert(!CheckedMintable<fixy::exact_size<3>, int>);
static_assert(CheckedMintable<fixy::in_range<0, 100>, int>);
static_assert(!CheckedMintable<fixy::in_range<0, 100>, OnlyAtMost>);
static_assert(!CheckedMintable<fixy::in_range<0, 100>, Unordered>);

// The other named refinements are defined on the payload that they are
// for, and on no payload that their predicate cannot read.  The checked
// door asks PredicateInvocableOn, so each refusal is a refusal at the mint.
template <auto Pred, typename... Payloads>
inline constexpr bool refuses_each_payload = (!fixy::PredicateInvocableOn<Pred, Payloads> && ...);

static_assert(fixy::PredicateInvocableOn<fixy::aligned<64>, int*> && refuses_each_payload<fixy::aligned<64>, int, int&>,
              "AlignedTo<N, T> takes a pointer only");
static_assert(fixy::PredicateInvocableOn<fixy::bounded_above<10u>, unsigned>
                  && refuses_each_payload<fixy::bounded_above<10u>, Unordered, std::string>,
              "MaxBounded<Max, T> needs a T that holds Max exactly");
static_assert(fixy::PredicateInvocableOn<fixy::non_empty, std::span<int>> && refuses_each_payload<fixy::non_empty, int>,
              "NonEmpty<T> needs T::empty()");
static_assert(fixy::PredicateInvocableOn<fixy::non_zero, int> && refuses_each_payload<fixy::non_zero, Unordered>,
              "NonZero<T> needs raw() or a comparison with T{}");

// ── The implication relation is the namespace ────────────────────────

namespace ffc = ::foundation::fail_closed;
namespace rel = ::fixy::refined;

// The four atomic edges are members, and every other atomic pair is
// not.  non_zero ⇒ non_null is the fifth atomic step, and it is a
// narrowing edge, which fail_closed does not count as an edge.
static_assert(ffc::edge_count<^^rel::admitted_implications>() == 4);
static_assert(
    !ffc::Admitted<^^rel::admitted_implications, rel::predicate_t<fixy::non_zero>, rel::predicate_t<fixy::non_null>>);
static_assert(fixy::PredicateImplies<fixy::non_zero, fixy::non_null>, "the narrowing edge is a step of the relation");
static_assert(ffc::Admitted<^^rel::admitted_implications, rel::predicate_t<fixy::positive>,
                            rel::predicate_t<fixy::non_negative>>);
static_assert(!ffc::Admitted<^^rel::admitted_implications, rel::predicate_t<fixy::non_negative>,
                             rel::predicate_t<fixy::positive>>);
static_assert(fixy::PredicateImplies<fixy::positive, fixy::non_negative>);
static_assert(fixy::PredicateImplies<fixy::positive, fixy::non_zero>);
static_assert(fixy::PredicateImplies<fixy::power_of_two, fixy::non_zero>);
static_assert(!fixy::PredicateImplies<fixy::non_negative, fixy::positive>);
static_assert(!fixy::PredicateImplies<fixy::non_zero, fixy::positive>);
static_assert(!fixy::PredicateImplies<fixy::positive, fixy::positive>,
              "reflexivity is supplied by the subsort machinery");
static_assert(!fixy::PredicateImplies<fixy::is_zero, fixy::non_negative>, "is_zero takes part in no implication");

// A parameterised family answers through its rule, and a rule declared
// anywhere but in the namespace is inert.
static_assert(fixy::PredicateImplies<fixy::aligned<64>, fixy::aligned<8>>);
static_assert(!fixy::PredicateImplies<fixy::aligned<8>, fixy::aligned<64>>);
static_assert(!fixy::PredicateImplies<fixy::aligned<16>, fixy::aligned<32>>, "16 is not a multiple of 32");
static_assert(fixy::PredicateImplies<fixy::bounded_above<10>, fixy::bounded_above<20>>);
static_assert(!fixy::PredicateImplies<fixy::bounded_above<20>, fixy::bounded_above<10>>);
static_assert(fixy::PredicateImplies<fixy::in_range<3, 7>, fixy::bounded_above<7>>);
static_assert(fixy::PredicateImplies<fixy::in_range<3, 7>, fixy::bounded_above<8>>,
              "the relation chains: in_range<3, 7> ⇒ bounded_above<7> ⇒ bounded_above<8>");
static_assert(!fixy::PredicateImplies<fixy::in_range<3, 9>, fixy::bounded_above<8>>, "the chain keeps the ceiling");
static_assert(!fixy::PredicateImplies<fixy::bounded_above<8>, fixy::in_range<3, 7>>, "a chain runs one way");

// The families compare bounds of different signedness by value.  A
// conversion turns -1 into the largest unsigned value, and then admits
// each refusal below.
static_assert(!fixy::PredicateImplies<fixy::bounded_above<9u>, fixy::bounded_above<-1>>);
static_assert(!fixy::PredicateImplies<fixy::bounded_below<-1>, fixy::bounded_below<9u>>);
static_assert(!fixy::PredicateImplies<fixy::in_range<-5, 5>, fixy::in_range<0u, 10u>>);
static_assert(!fixy::PredicateImplies<fixy::divisible_by<-8>, fixy::divisible_by<4>>);
static_assert(!fixy::PredicateImplies<fixy::in_range<0u, 255u>, fixy::non_zero>);
static_assert(fixy::PredicateImplies<fixy::in_range<5u, 9u>, fixy::bounded_above<20>>);
static_assert(fixy::PredicateImplies<fixy::bounded_above<9>, fixy::bounded_above<20u>>);
static_assert(fixy::PredicateImplies<fixy::divisible_by<8u>, fixy::divisible_by<4>>);
static_assert(fixy::PredicateImplies<fixy::in_range<1u, 255u>, fixy::non_zero>);

inline constexpr auto even = [](auto x) constexpr noexcept { return x % 2 == 0; };

namespace not_the_relation {
inline constexpr ffc::edge<rel::predicate_t<even>, rel::predicate_t<fixy::non_negative>> even_implies_non_negative{};
}  // namespace not_the_relation

static_assert(ffc::Admitted<^^not_the_relation, rel::predicate_t<even>, rel::predicate_t<fixy::non_negative>>);
static_assert(!fixy::PredicateImplies<even, fixy::non_negative>, "an edge outside admitted_implications is inert");

// Every member of the namespace is an edge or a rule, and the fold of
// the header over them is reachable from here.
static_assert(fixy::detail::refined_edge_walk::every_edge_holds());

// A rule is a function of type rule_signature, and the walk calls each
// one.  No rule can be inert because a separate marker is missing.
[[nodiscard]] consteval std::size_t rule_count() noexcept {
    std::size_t count = 0;
    for (auto const m : std::meta::members_of(^^rel::admitted_implications, std::meta::access_context::unchecked())) {
        if (rel::is_rule(m)) ++count;
    }
    return count;
}
static_assert(rule_count() == 15, "one rule per parameterised family: four from Predicates.h's own families, "
                                  "the two combinator rules, and nine from the algebra.  A chain reaches four "
                                  "bridges that the namespace does not state.");

// ── The extraction traits ────────────────────────────────────────────

static_assert(fixy::IsRefined<Refined<fixy::positive, int>>);
static_assert(fixy::IsRefined<SealedRefined<fixy::positive, int> const&>);
static_assert(!fixy::IsRefined<int>);
static_assert(!fixy::IsRefined<fixy::Linear<Refined<fixy::positive, int>>>, "a Linear over a Refined is a Linear");
static_assert(fixy::IsRefined<fixy::RefinedLinear<fixy::positive, int>>, "a Refined over a Linear is a Refined");
static_assert(std::is_same_v<fixy::refined_value_t<Refined<lo_set, TwoWords>>, TwoWords>);
static_assert(std::is_same_v<fixy::refined_predicate_type_t<Refined<lo_set, TwoWords>>, rel::predicate_t<lo_set>>);
static_assert(fixy::refined_is_sealed_v<SealedRefined<lo_set, TwoWords>>);
static_assert(!fixy::refined_is_sealed_v<Refined<lo_set, TwoWords>>);

// A class derived from a Refined is not a Refined: the traits are strict
// identity, so a wrapper cannot inherit its way into a refinement.
struct DerivedFromRefined : Refined<fixy::positive, int> {};
static_assert(!fixy::IsRefined<DerivedFromRefined>);

// ── Runtime cells ────────────────────────────────────────────────────

int check_value_paths() {
    int volatile vol = 42;
    int seed = vol;

    Refined<fixy::positive, int> r = fixy::mint_refined<fixy::positive>(seed);
    if (r.value() != 42) return 10;

    Refined<fixy::positive, int> copied = r;
    if (!(copied == r)) return 11;
    copied = fixy::mint_refined<fixy::positive>(seed + 1);
    if (!(r < copied)) return 12;

    int out = std::move(copied).into();
    if (out != 43) return 13;

    SealedRefined<fixy::positive, int> from_r{std::move(r)};
    if (from_r.value() != 42) return 14;

    TwoWords words{.lo = static_cast<std::uint64_t>(seed), .hi = 0};
    Refined<lo_set, TwoWords> wrapped = fixy::mint_refined<lo_set>(words);
    if (!(wrapped.value() == words)) return 15;

    fixy::FixedArray<int, 3> const numbers{1, 2, 3};
    fixy::View<int const> const whole = numbers.view();
    fixy::NonEmptyView<int const> elements = fixy::mint_refined<fixy::length_ge<std::size_t{1}>>(whole);
    if (elements.value().size() != 3) return 16;

    int* target = &seed;
    fixy::NonNull<int*> non_null = fixy::mint_refined<fixy::non_null>(target);
    if (non_null.value() != &seed) return 17;

    // The relation the pointer edges state, witnessed on a value.
    if (!fixy::non_zero(non_null.value())) return 18;
    int* null = nullptr;
    if (fixy::non_zero(null)) return 19;
    if (!fixy::is_zero(null)) return 20;
    return 0;
}

// The checked mint aborts at runtime on a value the predicate refuses;
// the trusted mint does not.  Each refused mint runs in a child through
// expect_dies of the Check family, and each admitted mint runs in the test
// process.
int check_contracts_abort() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    int volatile vol = -1;
    int const refused = vol;

    expect_dies(
        test, [refused] noexcept { (void)fixy::mint_refined<fixy::positive>(refused); },
        ::fixy::TextView{"foundation: contract violation: Pred(v)"});
    expect_dies(
        test, [refused] noexcept { (void)fixy::mint_sealed_refined<fixy::positive>(refused); },
        ::fixy::TextView{"foundation: contract violation: Pred(v)"});
    (void)fixy::mint_refined_trusted<fixy::positive>(fixy::mint_trusted_refinement_key(kTest), refused);
    (void)fixy::mint_sealed_refined_trusted<fixy::positive>(fixy::mint_trusted_refinement_key(kTest), refused);

    int const admitted = -vol;
    if (fixy::mint_refined<fixy::positive>(admitted).value() != admitted) return 34;

    fixy::Bounded<0, 100, int> bounded = fixy::mint_refined<fixy::in_range<0, 100>>(admitted);
    if (bounded.value() != 1) return 35;
    int const beyond = 101;
    expect_dies(
        test, [beyond] noexcept { (void)fixy::mint_refined<fixy::in_range<0, 100>>(beyond); },
        ::fixy::TextView{"foundation: contract violation: Pred(v)"});
    return 0;
}

// The mint overload that names the value type, the trusted door's value
// passthrough, and each named alias built over a predicate.
int check_refined_doors_and_aliases() {
    int volatile vol = 42;
    int seed = vol;

    auto named = fixy::mint_refined<fixy::positive, int>(seed);
    if (named.value() != 42) return 40;
    static_assert(std::is_same_v<decltype(named), Refined<fixy::positive, int>>);

    // The trusted door carries a value the predicate would refuse.
    int sentinel = -seed;
    Refined<fixy::positive, int> trusted =
        fixy::mint_refined_trusted<fixy::positive>(fixy::mint_trusted_refinement_key(kTest), sentinel);
    if (trusted.value() != -42) return 41;

    Refined<fixy::positive, int> lo = fixy::mint_refined<fixy::positive>(seed);
    Refined<fixy::positive, int> hi = fixy::mint_refined<fixy::positive>(seed + 1);
    if ((lo <=> hi) != std::strong_ordering::less) return 42;

    Refined<fixy::bounded_above<128u>, unsigned int> capped =
        fixy::mint_refined<fixy::bounded_above<128u>>(static_cast<unsigned int>(seed));
    if (capped.value() != 42u) return 43;

    Refined<fixy::in_range<0, 100>, int> ranged = fixy::mint_refined<fixy::in_range<0, 100>>(seed);
    if (ranged.value() != 42) return 44;

    int arr[3] = {1, 2, 3};
    std::span<int> sp{arr};
    Refined<fixy::length_ge<1>, std::span<int>> at_least_one = fixy::mint_refined<fixy::length_ge<1>>(sp);
    if (at_least_one.value().size() != 3) return 45;

    fixy::NonZero<int> non_zero = fixy::mint_refined<fixy::non_zero>(seed);
    if (non_zero.value() != 42) return 46;

    fixy::NonEmpty<std::span<int>> non_empty = fixy::mint_refined<fixy::non_empty>(sp);
    if (non_empty.value().size() != 3) return 47;

    // The refinement sits outside the linear wrapper, in the canonical
    // order.  The checked mint runs the predicate through the read door of
    // the Linear and takes no copy, and the proof rides with the one use
    // that the wrapper allows.  The use comes before each return, so no path
    // leaves the value live.
    fixy::RefinedLinear<holds_positive, int> linear = fixy::mint_refined<holds_positive>(fixy::mint_linear<int>(seed));
    int const linear_read = linear.value().peek();
    int const linear_consumed = std::move(linear).into().consume();
    if (linear_read != 42) return 48;
    if (linear_consumed != 42) return 49;

    return 0;
}

// The sealed twin has no into(), so its doors are the two mints, the
// promotion from an unsealed Refined, and the value-copy operations.
int check_sealed_doors() {
    int volatile vol = 5;
    int seed = vol;

    SealedRefined<fixy::positive, int> five = fixy::mint_sealed_refined<fixy::positive>(seed);
    if (five.value() != 5) return 60;

    auto named = fixy::mint_sealed_refined<fixy::positive, int>(seed);
    if (named.value() != 5) return 61;
    static_assert(std::is_same_v<decltype(named), SealedRefined<fixy::positive, int>>);

    int sentinel = -3 * seed / 5;
    SealedRefined<fixy::positive, int> trusted =
        fixy::mint_sealed_refined_trusted<fixy::positive>(fixy::mint_trusted_refinement_key(kTest), sentinel);
    if (trusted.value() != -3) return 62;

    Refined<fixy::positive, int> unsealed = fixy::mint_refined<fixy::positive>(seed * 2);
    SealedRefined<fixy::positive, int> promoted{std::move(unsealed)};
    if (promoted.value() != 10) return 63;

    SealedRefined<fixy::positive, int> same = fixy::mint_sealed_refined<fixy::positive>(seed);
    if (!(five == same)) return 64;
    SealedRefined<fixy::positive, int> lower = fixy::mint_sealed_refined<fixy::positive>(seed - 1);
    if ((lower <=> five) != std::strong_ordering::less) return 65;

    SealedRefined<fixy::positive, int> copied = five;
    if (copied.value() != 5) return 66;
    SealedRefined<fixy::positive, int> moved = std::move(copied);
    if (moved.value() != 5) return 67;

    return 0;
}

// Driving the combinators with non-constant arguments and a move-only
// payload catches the consteval, substitution and inline-body bugs that
// a block of compile-time assertions alone would mask.  Nothing here can
// fail at run time; the value is that the bodies are instantiated.
void instantiate_every_combinator_at_runtime() noexcept {
    int volatile vol = 42;  // defeats constant folding
    int x = vol;
    constexpr auto pred = fixy::all_of<fixy::positive, fixy::bounded_above<100>>;
    bool ok = pred(x);
    static_cast<void>(ok);

    Refined<fixy::all_of<fixy::positive, fixy::bounded_above<100>>, int> composed =
        fixy::mint_refined<fixy::all_of<fixy::positive, fixy::bounded_above<100>>>(x);
    static_cast<void>(composed);

    // The wrapper must not demand a copyable payload, which a combinator
    // could reintroduce by accident.  Minting through the trusted door
    // keeps this about type composition rather than about the predicate
    // being callable on a move-only value.
    struct MoveOnly {
        int v_ = 0;
        constexpr MoveOnly() noexcept = default;
        constexpr explicit MoveOnly(int v) noexcept : v_{v} {}
        MoveOnly(const MoveOnly&) = delete;
        MoveOnly(MoveOnly&&) noexcept = default;
        MoveOnly& operator=(const MoveOnly&) = delete;
        MoveOnly& operator=(MoveOnly&&) noexcept = default;
    };
    static_assert(!std::is_copy_constructible_v<MoveOnly>);
    static_assert(std::is_move_constructible_v<MoveOnly>);

    using RmoT = Refined<fixy::positive, MoveOnly>;
    MoveOnly mo{vol};
    RmoT rmo = fixy::mint_refined_trusted<fixy::positive>(fixy::mint_trusted_refinement_key(kTest), std::move(mo));
    static_assert(sizeof(RmoT) == sizeof(MoveOnly), "Refined<P, MoveOnly> must EBO-collapse to sizeof(MoveOnly) "
                                                    "regardless of T's copyability");
    static_cast<void>(rmo);

    alignas(64) int buf[16] = {};
    fixy::AlignedTo<64, int*> ap = fixy::mint_refined<fixy::aligned<64>>(static_cast<int*>(buf));
    static_cast<void>(ap);

    std::array<int, 8> arr8_runtime{};
    fixy::Sized<8, std::array<int, 8>> sized = fixy::mint_refined<fixy::exact_size<8>>(arr8_runtime);
    static_cast<void>(sized);

    fixy::Bounded<0, 100, int> bd = fixy::mint_refined<fixy::in_range<0, 100>>(x);
    static_cast<void>(bd);

    fixy::Capped<255, std::uint32_t> cap =
        fixy::mint_refined<fixy::bounded_above<255>>(static_cast<std::uint32_t>(vol));
    static_cast<void>(cap);

    fixy::Floored<1, int> fl = fixy::mint_refined<fixy::bounded_below<1>>(x);
    static_cast<void>(fl);

    std::size_t volatile big = 1024;
    fixy::DivisibleByN<4, std::size_t> dN = fixy::mint_refined<fixy::divisible_by<4>>(big);
    static_cast<void>(dN);

    // The composed predicate accepts a pointer argument because both of
    // its conjuncts do.
    Refined<fixy::all_of<fixy::non_null, fixy::aligned<64>>, void*> aligned_nonnull_ptr =
        fixy::mint_refined<fixy::all_of<fixy::non_null, fixy::aligned<64>>>(static_cast<void*>(buf));
    static_cast<void>(aligned_nonnull_ptr);
}

// A weakening constrained on the relation, the shape a caller writes.
// The weakening does not evaluate the predicate again, because the
// relation proves it.
template <auto P, auto Q, class T>
    requires fixy::PredicateImplies<P, Q>
[[nodiscard]] constexpr Refined<Q, T> weaken_along_the_relation(Refined<P, T>&& refined) noexcept {
    return fixy::mint_refined_trusted<Q>(fixy::mint_trusted_refinement_key(kTest), std::move(refined).into());
}

// Each weakening below holds only through a chain, and a run-time value
// crosses it unchanged.
[[nodiscard]] int check_chained_weakening() noexcept {
    int volatile vol = 7;  // defeats constant folding
    Refined<fixy::in_range<5, 9>, int> narrow = fixy::mint_refined<fixy::in_range<5, 9>>(int{vol});
    Refined<fixy::bounded_above<20>, int> wide =
        weaken_along_the_relation<fixy::in_range<5, 9>, fixy::bounded_above<20>>(std::move(narrow));
    if (wide.value() != 7) return 70;
    if (!fixy::bounded_above<20>(wide.value())) return 71;

    Refined<fixy::in_range<5, 9>, int> again = fixy::mint_refined<fixy::in_range<5, 9>>(int{vol});
    Refined<fixy::non_zero, int> non_zero =
        weaken_along_the_relation<fixy::in_range<5, 9>, fixy::non_zero>(std::move(again));
    if (non_zero.value() != 7) return 72;

    std::array<int, 3> three{1, 2, 3};
    fixy::Sized<3, std::array<int, 3>> sized = fixy::mint_refined<fixy::exact_size<3>>(three);
    fixy::NonEmpty<std::array<int, 3>> non_empty =
        weaken_along_the_relation<fixy::exact_size<3>, fixy::non_empty>(std::move(sized));
    if (non_empty.value().size() != 3) return 73;
    return 0;
}

// ── The relation against brute force ─────────────────────────────────
//
// For each ordered pair of predicates of a roster that the relation
// admits, no value of a fixed set satisfies the premise and fails the
// conclusion.  The rosters cover each edge and each rule of
// fixy/PredicateImplies.h: the integer roster the bounds, the divisors, the
// signs and the two combinators, the pointer roster each alignment from
// 1 to 64 and the null tests, and the size roster the lengths.  The pointer
// values are 256 consecutive bytes, so each residue of an address modulo 64
// occurs, and the null pointer.  The ranges are fixed, and no value comes
// from a seed.

// A container of a count of cells, the value of the size predicates: it
// answers size and empty as a container does.
struct counted_cells final {
    unsigned long count = 0;
    [[nodiscard]] constexpr unsigned long size() const noexcept { return count; }
    [[nodiscard]] constexpr bool empty() const noexcept { return count == 0; }
};

// True when Premise implies Conclusion on each value that check reaches,
// or when the relation does not admit the pair.
template <auto Premise, auto Conclusion, class Check>
[[nodiscard]] bool admitted_pair_holds(Check const& check) noexcept {
    if constexpr (fixy::PredicateImplies<Premise, Conclusion>) {
        return check(Premise, Conclusion);
    } else {
        return true;
    }
}

template <class Check, auto Premise, auto... Conclusions>
[[nodiscard]] bool each_conclusion_holds(Check const& check) noexcept {
    return (admitted_pair_holds<Premise, Conclusions>(check) && ...);
}

template <class Check, auto... Predicates>
[[nodiscard]] bool each_admitted_pair_holds(Check const& check) noexcept {
    return (each_conclusion_holds<Check, Predicates, Predicates...>(check) && ...);
}

int check_implications_against_brute_force() {
    auto const on_integers = [](auto const& premise, auto const& conclusion) noexcept {
        for (int value = -24; value <= 24; ++value) {
            if (premise(value) && !conclusion(value)) return false;
        }
        return true;
    };
    if (!each_admitted_pair_holds<
            decltype(on_integers), fixy::positive, fixy::non_negative, fixy::non_zero, fixy::is_zero,
            fixy::power_of_two, fixy::bounded_above<-1>, fixy::bounded_above<0>, fixy::bounded_above<3>,
            fixy::bounded_below<-1>, fixy::bounded_below<0>, fixy::bounded_below<1>, fixy::bounded_below<2>,
            fixy::in_range<-3, -1>, fixy::in_range<0, 3>, fixy::in_range<1, 3>, fixy::in_range<-3, 3>,
            fixy::divisible_by<1>, fixy::divisible_by<2>, fixy::divisible_by<3>, fixy::divisible_by<4>,
            fixy::divisible_by<6>, fixy::all_of<fixy::positive, fixy::bounded_above<3>>,
            fixy::any_of<fixy::is_zero, fixy::positive>>(on_integers)) {
        return 80;
    }

    ::fixy::FixedList<char, 256> cells{};
    for (int index = 0; index < 256; ++index) {
        static_cast<void>(cells.append('\0').expect("the list holds 256 cells"));
    }
    auto const on_addresses = [&cells](auto const& premise, auto const& conclusion) noexcept {
        if (premise(static_cast<char const*>(nullptr)) && !conclusion(static_cast<char const*>(nullptr))) return false;
        for (char const& cell : cells) {
            if (premise(&cell) && !conclusion(&cell)) return false;
        }
        return true;
    };
    if (!each_admitted_pair_holds<decltype(on_addresses), fixy::aligned<1>, fixy::aligned<2>, fixy::aligned<4>,
                                  fixy::aligned<8>, fixy::aligned<16>, fixy::aligned<32>, fixy::aligned<64>,
                                  fixy::non_null, fixy::non_zero, fixy::is_zero>(on_addresses)) {
        return 81;
    }

    auto const on_sizes = [](auto const& premise, auto const& conclusion) noexcept {
        for (unsigned long count = 0; count <= 6; ++count) {
            counted_cells const counted{.count = count};
            if (premise(counted) && !conclusion(counted)) return false;
        }
        return true;
    };
    if (!each_admitted_pair_holds<decltype(on_sizes), fixy::length_ge<0>, fixy::length_ge<1>, fixy::length_ge<2>,
                                  fixy::length_ge<4>, fixy::exact_size<0>, fixy::exact_size<1>, fixy::exact_size<3>,
                                  fixy::non_empty>(on_sizes)) {
        return 82;
    }
    return 0;
}

}  // namespace

int main() {
    instantiate_every_combinator_at_runtime();

    if (int rc = check_implications_against_brute_force(); rc != 0) return rc;
    if (int rc = check_chained_weakening(); rc != 0) return rc;
    if (int rc = check_value_paths(); rc != 0) return rc;
    if (int rc = check_refined_doors_and_aliases(); rc != 0) return rc;
    if (int rc = check_sealed_doors(); rc != 0) return rc;
    if (int rc = check_contracts_abort(); rc != 0) return rc;
    return 0;
}
