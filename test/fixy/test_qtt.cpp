// Sentinel TU for fixy/Qtt.h: the two usage grades collapse to sizeof(T),
// the wrapper is move-only with one door, consume takes an rvalue only,
// and the mutating accessors write through a live wrapper without
// spending the usage the grade counts.
//
// This is the header as each build gives it.  The runtime checks that
// make the grade exactly-once rather than at-most-once live behind
// CRUCIBLE_QTT_TRACK_CONSUME, which each test build sets, and
// test_qtt_tracked.cpp exercises them.  The claims of the size hold in a
// Release build, where the checks are absent by construction.  Each cell
// below consumes each Linear, so it passes in a tracked build too.

#include <fixy/Core.h>
#include <fixy/Qtt.h>

#include <foundation/algebra/GradedTrait.h>
#include <foundation/algebra/lattices/QttSemiring.h>

#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

namespace {

namespace fa = ::foundation::algebra;
using ::fixy::Affine;
using ::fixy::Linear;
using QttGrade = fa::lattices::QttGrade;

struct TwoWords {
    std::uint64_t lo = 0;
    std::uint64_t hi = 0;
};

// Regime 1: the grade is empty and collapses under EBO.  The tracked build of
// a test preset adds one bool beside a T with no niche.
constexpr bool kTracked = ::fixy::qtt_consume_tracked;
static_assert(kTracked || sizeof(Linear<int>) == sizeof(int));
static_assert(kTracked || sizeof(Linear<double>) == sizeof(double));
static_assert(kTracked || sizeof(Linear<TwoWords>) == sizeof(TwoWords));
static_assert(alignof(Linear<TwoWords>) == alignof(TwoWords));
static_assert(kTracked || sizeof(Affine<int>) == sizeof(int));
static_assert(kTracked || sizeof(Affine<double>) == sizeof(double));
static_assert(kTracked || sizeof(Affine<TwoWords>) == sizeof(TwoWords));
static_assert(alignof(Affine<TwoWords>) == alignof(TwoWords));

// The two aliases are the one template at its two bounded grades.
static_assert(std::is_same_v<Linear<int>, ::fixy::Qtt<QttGrade::One, int>>);
static_assert(std::is_same_v<Affine<int>, ::fixy::Qtt<QttGrade::AtMostOne, int>>);
static_assert(!std::is_same_v<Linear<int>, Affine<int>>);

template <auto Grade>
concept CanNameQtt = requires { typename ::fixy::Qtt<Grade, int>; };

static_assert(CanNameQtt<QttGrade::One>);
static_assert(CanNameQtt<QttGrade::AtMostOne>);
static_assert(!CanNameQtt<QttGrade::Zero>, "an erased value is held by no run time, so no wrapper holds it");
static_assert(!CanNameQtt<QttGrade::Omega>, "an unrestricted value is the bare T");
static_assert(!CanNameQtt<1>, "the grade is a QttGrade, not an integer");

// Move-only.
static_assert(!std::is_copy_constructible_v<Linear<int>>);
static_assert(!std::is_copy_assignable_v<Linear<int>>);
static_assert(std::is_nothrow_move_constructible_v<Linear<int>>);
static_assert(std::is_nothrow_move_assignable_v<Linear<int>>);
static_assert(!std::is_copy_constructible_v<Affine<int>>);
static_assert(!std::is_copy_assignable_v<Affine<int>>);
static_assert(std::is_nothrow_move_constructible_v<Affine<int>>);
static_assert(std::is_nothrow_move_assignable_v<Affine<int>>);

// One door: no public constructor of any shape.
static_assert(!std::is_default_constructible_v<Linear<int>>);
static_assert(!std::is_constructible_v<Linear<int>, int>);
static_assert(!std::is_constructible_v<Linear<int>, std::in_place_t, int>);
static_assert(!std::is_default_constructible_v<Affine<int>>);
static_assert(!std::is_constructible_v<Affine<int>, int>);
static_assert(!std::is_constructible_v<Affine<int>, std::in_place_t, int>);

// consume takes an rvalue and nothing else.
template <typename W>
concept ConsumesLvalue = requires(W& w) { w.consume(); };
template <typename W>
concept ConsumesConstRvalue = requires(W const& w) { std::move(w).consume(); };
template <typename W>
concept ConsumesRvalue = requires(W&& w) { std::move(w).consume(); };

static_assert(!ConsumesLvalue<Linear<int>>);
static_assert(!ConsumesConstRvalue<Linear<int>>);
static_assert(ConsumesRvalue<Linear<int>>);
static_assert(!ConsumesLvalue<Affine<int>>);
static_assert(!ConsumesConstRvalue<Affine<int>>);
static_assert(ConsumesRvalue<Affine<int>>);

// The diagnostic surface agrees with the substrate.
static_assert(fa::GradedWrapper<Linear<int>>);
static_assert(fa::GradedWrapper<Affine<int>>);
static_assert(fa::is_graded_wrapper_v<Linear<int>>);
static_assert(fa::is_graded_wrapper_v<Affine<int>>);
static_assert(Linear<int>::lattice_name() == "QttSemiring::At<1>");
static_assert(Affine<int>::lattice_name()
              == "QttSemiring::At<\xE2\x89\xA4"
                 "1>");
static_assert(::fixy::ends_with(Linear<int>::value_type_name(), "int"));
static_assert(::fixy::ends_with(Affine<int>::value_type_name(), "int"));
static_assert(std::is_same_v<Linear<int>::lattice_type, fa::lattices::qtt::LinearGrade>);
static_assert(std::is_same_v<Affine<int>::lattice_type, fa::lattices::qtt::AffineGrade>);
static_assert(Linear<int>::modality == fa::ModalityKind::Absolute);
static_assert(Affine<int>::modality == fa::ModalityKind::Absolute);

// The rejection traits, read in both directions.  An empty table is not
// fail-closed here.  Each gate reads its trait negated, so a trait
// answering "no" to every type waives the duty rather than refusing it,
// and the gate becomes a tautology.  The cells below are what an armed
// recogniser answers.
static_assert(!::fixy::is_already_linear_v<int>);
static_assert(::fixy::is_already_linear_v<Linear<int>>);
static_assert(!::fixy::is_already_linear_v<Affine<int>>);
static_assert(!::fixy::is_already_consume_disciplined_v<int>);
static_assert(::fixy::is_already_consume_disciplined_v<Linear<int>>);
static_assert(::fixy::is_already_consume_disciplined_v<Affine<int>>);

// The mint is usable in a constant expression.  A temporary wrapper gives
// its value through consume, because a peek of a temporary is deleted.
constexpr int minted_and_consumed = ::fixy::mint_linear<int>(7).consume();
static_assert(minted_and_consumed == 7);
constexpr int affine_minted = ::fixy::mint_affine<int>(9).consume();
static_assert(affine_minted == 9);

// Each mint builds the payload from its arguments, and it refuses
// arguments that no constructor of the payload takes.
struct OnlyIntCtor {
    int value;
    constexpr explicit OnlyIntCtor(int held) noexcept : value{held} {}
};

template <typename T, typename... Args>
concept MintsLinear = requires(Args&&... args) { ::fixy::mint_linear<T>(std::forward<Args>(args)...); };
template <typename T, typename... Args>
concept MintsAffine = requires(Args&&... args) { ::fixy::mint_affine<T>(std::forward<Args>(args)...); };

static_assert(MintsLinear<OnlyIntCtor, int> && !MintsLinear<OnlyIntCtor, char const*> && !MintsLinear<OnlyIntCtor>);
static_assert(MintsAffine<OnlyIntCtor, int> && !MintsAffine<OnlyIntCtor, char const*> && !MintsAffine<OnlyIntCtor>);

// A destructor counter that distinguishes drop's two branches: a Linear
// drop destroys the value inside drop, an Affine drop destroys nothing.
struct Tracked {
    int* destroyed = nullptr;

    explicit Tracked(int* counter) noexcept : destroyed{counter} {}
    Tracked(Tracked&& other) noexcept : destroyed{std::exchange(other.destroyed, nullptr)} {}
    Tracked& operator=(Tracked&& other) noexcept {
        destroyed = std::exchange(other.destroyed, nullptr);
        return *this;
    }
    Tracked(const Tracked&) = delete;
    Tracked& operator=(const Tracked&) = delete;
    ~Tracked() {
        if (destroyed != nullptr) ++*destroyed;
    }
};

int check_drop_branches() {
    int linear_destroyed = 0;
    {
        Linear<Tracked> owned = ::fixy::mint_linear<Tracked>(&linear_destroyed);
        drop(std::move(owned));
        if (linear_destroyed != 1) return 10;
    }
    if (linear_destroyed != 1) return 11;

    int affine_destroyed = 0;
    {
        Affine<Tracked> maybe = ::fixy::mint_affine<Tracked>(&affine_destroyed);
        drop(std::move(maybe));
        if (affine_destroyed != 0) return 12;
    }
    if (affine_destroyed != 1) return 13;

    return 0;
}

// Each Linear ends at its consume, before each return of the function, so no
// path leaves one live.
int check_consume_and_move() {
    Linear<std::unique_ptr<int>> owned = ::fixy::mint_linear<std::unique_ptr<int>>(std::make_unique<int>(5));
    const int owned_value = *owned.peek();
    Linear<std::unique_ptr<int>> moved = std::move(owned);
    const int moved_value = *moved.peek();
    std::unique_ptr<int> out = std::move(moved).consume();
    if (owned_value != 5) return 20;
    if (moved_value != 5) return 21;
    if (out == nullptr || *out != 5) return 22;

    Affine<std::unique_ptr<int>> speculative = ::fixy::mint_affine<std::unique_ptr<int>>(std::make_unique<int>(6));
    Affine<std::unique_ptr<int>> kept = std::move(speculative);
    if (*kept.peek() != 6) return 23;

    return 0;
}

// The two doors that write through a live wrapper: the mutable peek of an
// Affine, and the swap, in both its free and its member spelling.  Neither
// counts as a use, so the bound is still owed after them.  A Linear has no
// mutable peek, so a change of its value is a consume and a new mint.
int check_peek_mut_and_swap() {
    volatile int raw = 41;
    const int seed = raw;

    // Each Linear ends at its consume, before each return of this function, so
    // no path leaves one live.
    Linear<int> first = ::fixy::mint_linear<int>(seed + 1);
    const int first_value = first.peek();
    Linear<int> a = ::fixy::mint_linear<int>(std::move(first).consume() + 58);
    const int a_minted = a.peek();
    Linear<int> b = ::fixy::mint_linear<int>(7);
    swap(a, b);
    const int a_swapped = a.peek();
    const int b_swapped = b.peek();
    a.swap(b);
    const int a_swapped_back = a.peek();
    const int b_swapped_back = b.peek();

    // The bound is still owed, so both ends are consumed.
    const int a_consumed = std::move(a).consume();
    const int b_consumed = std::move(b).consume();
    if (first_value != 42) return 30;
    if (a_minted != 100) return 31;
    if (a_swapped != 7 || b_swapped != 100) return 32;
    if (a_swapped_back != 100 || b_swapped_back != 7) return 33;
    if (a_consumed != 100) return 34;
    if (b_consumed != 7) return 35;

    Affine<int> aa = ::fixy::mint_affine<int>(seed + 1);
    if (aa.peek() != 42) return 36;
    aa.peek_mut() = 100;
    if (aa.peek() != 100) return 37;

    Affine<int> ab = ::fixy::mint_affine<int>(7);
    swap(aa, ab);
    if (aa.peek() != 7 || ab.peek() != 100) return 38;
    aa.swap(ab);
    if (aa.peek() != 100 || ab.peek() != 7) return 39;

    if (std::move(aa).consume() != 100) return 40;

    // The zero-uses corner of the at-most-once bound: ab leaves scope
    // without being consumed or dropped, which is the whole difference
    // between Affine and Linear.
    if (ab.peek() != 7) return 41;

    return 0;
}

// An Option of a Linear of a Ref.  A Ref states a niche, and a tracked Linear
// of a test build keeps its consume state in that niche.  The niche has one
// user: the Option keeps its own flag, so an empty Option and a consumed
// Linear never read one value.  Each step gives the same result in a test
// build and in a Release build.  A wrong state ends the process, so no path
// leaves the cell with a full Option.
int check_option_of_a_linear_ref() {
    int target = 5;
    auto lent = ::fixy::to(target);
    using Lent = decltype(lent);
    using Held = Linear<Lent>;
    static_assert(sizeof(::fixy::Option<Held>) > sizeof(Held),
                  "an Option of a Linear keeps its own flag, so it never reads the niche that the tracker writes");

    ::fixy::Option<Held> held{};
    if (!held.is_none()) ::fixy::fatal("a new Option of a Linear of a Ref is empty");
    held.fill(::fixy::mint_linear<Lent>(lent));
    if (held.is_none()) ::fixy::fatal("a filled Option of a Linear of a Ref is full");
    ::fixy::Option<Held> taken = held.take();
    if (!held.is_none()) ::fixy::fatal("take leaves the Option of a Linear of a Ref empty");
    if (taken.is_none()) ::fixy::fatal("take gives the Linear of a Ref in a full Option");
    Held consumed = std::move(taken).expect("the taken Option holds the Linear");
    Lent const out = std::move(consumed).consume();
    return *out == 5 ? 0 : 50;
}

}  // namespace

int main() {
    if (int rc = check_peek_mut_and_swap(); rc != 0) return rc;
    if (int rc = check_drop_branches(); rc != 0) return rc;
    if (int rc = check_consume_and_move(); rc != 0) return rc;
    if (int rc = check_option_of_a_linear_ref(); rc != 0) return rc;

    return 0;
}
