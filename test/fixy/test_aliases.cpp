// Sentinel TU for fixy/Aliases.h: the F* row names order as a chain of
// budgets, the Is* concepts read that order, and the value forms Pure
// and Tot are the DetSafe band over a Computation, for a copyable and a
// move-only payload alike.

#include <fixy/Aliases.h>

#include <fixy/Bands.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Computation.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>

#include <cstdio>
#include <memory>
#include <type_traits>
#include <utility>

namespace {

using ::fixy::Computation;
using ::fixy::Effect;
using ::fixy::Row;

// The context of the test, which makes the key of a DetSafe band (the keys of
// fixy/Bands.h).
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

struct MoveOnlyValue {
    int v{0};
    constexpr MoveOnlyValue() = default;
    constexpr explicit MoveOnlyValue(int x) noexcept : v{x} {}
    MoveOnlyValue(MoveOnlyValue const&) = delete;
    MoveOnlyValue& operator=(MoveOnlyValue const&) = delete;
    constexpr MoveOnlyValue(MoveOnlyValue&&) noexcept = default;
    constexpr MoveOnlyValue& operator=(MoveOnlyValue&&) noexcept = default;
};

// The rows are the budgets a caller row is checked against.
static_assert(fixy::IsPure<Row<>>);
static_assert(!fixy::IsPure<Row<Effect::Block>>);
static_assert(fixy::IsDiv<Row<Effect::Div>>);
static_assert(!fixy::IsDiv<Row<Effect::Block>>, "a kernel wait is not divergence");
static_assert(fixy::IsST<Row<Effect::Alloc, Effect::IO>>);
static_assert(!fixy::IsST<Row<Effect::Bg>>);
static_assert(fixy::IsAll<Row<Effect::Bg, Effect::Init, Effect::Test>>);

// The value forms compile for int and for a move-only payload, and each
// is the Pure-tier DetSafe band over the Computation, so it costs
// sizeof(T) and answers the band queries.
using PureInt = fixy::Pure<int>;
using PureMove = fixy::Pure<MoveOnlyValue>;
using TotIoInt = fixy::Tot<Row<Effect::IO>, int>;
using TotIoMove = fixy::Tot<Row<Effect::IO>, MoveOnlyValue>;

static_assert(sizeof(PureInt) == sizeof(int));
static_assert(sizeof(PureMove) == sizeof(MoveOnlyValue));
static_assert(sizeof(TotIoInt) == sizeof(int));
static_assert(sizeof(TotIoMove) == sizeof(MoveOnlyValue));

static_assert(fixy::IsBandOf<fixy::DetSafeLattice, PureInt>);
static_assert(fixy::IsBandOf<fixy::DetSafeLattice, TotIoMove>);
static_assert(fixy::band_tier_v<PureInt> == fixy::DetSafeTier_v::Pure);
static_assert(fixy::band_tier_v<TotIoMove> == fixy::DetSafeTier_v::Pure);
static_assert(std::is_same_v<fixy::band_value_t<PureMove>, Computation<Row<>, MoveOnlyValue>>);
static_assert(std::is_same_v<fixy::band_value_t<TotIoInt>::row_type, Row<Effect::IO>>);

// Tot keeps the row it names.  It is Pure exactly at the pure row, so an
// effectful Tot does not collapse into Pure.
template <typename R>
inline constexpr bool tot_is_pure = std::is_same_v<fixy::Tot<R, int>, fixy::Pure<int>>;
static_assert(tot_is_pure<fixy::PureRow> && !tot_is_pure<Row<Effect::IO>> && !tot_is_pure<fixy::DivRow>
              && !tot_is_pure<fixy::STRow> && !tot_is_pure<fixy::AllRow>);

static_assert(std::is_copy_constructible_v<PureInt>);
static_assert(!std::is_copy_constructible_v<PureMove>);
static_assert(std::is_move_constructible_v<PureMove>);
static_assert(std::is_move_constructible_v<TotIoMove>);

// A Pure value is admissible wherever PhiloxRng is required.
static_assert(fixy::satisfies_v<PureInt, fixy::DetSafeTier_v::PhiloxRng>);
static_assert(fixy::satisfies_v<TotIoInt, fixy::DetSafeTier_v::Pure>);

// The empty-row Computation opens with extract; a Tot over a non-empty
// row does not.
template <typename C>
concept can_extract = requires(C c) { std::move(c).extract(); };
static_assert(can_extract<fixy::band_value_t<PureInt>>);
static_assert(!can_extract<fixy::band_value_t<TotIoInt>>);

// A Tot over a non-empty row opens with run, in a context whose row covers
// the row of the value.  The row of every atom claims the background atom
// and the test atom, and no context holds the two, so such a value has no
// exit.
using TestRow = Row<Effect::Test, Effect::Alloc, Effect::IO, Effect::Block>;
using TestCtx = ::foundation::effects::ExecCtx<::foundation::effects::Test, TestRow>;
template <typename C, typename CtxT>
concept runs_in = requires(C const& c, CtxT const& ctx) { c.run(ctx); };
static_assert(runs_in<fixy::band_value_t<TotIoInt>, TestCtx>);
static_assert(!runs_in<fixy::band_value_t<fixy::Tot<fixy::AllRow, int>>, TestCtx>);

constexpr PureInt pinned =
    fixy::mint_band<PureInt>(fixy::mint_det_safe_key(kTest), Computation<Row<>, int>::mint_computation(42));

// An engaged row is built only by the witnessed mint, under a context
// that owns the atom.
using IoCtx = ::foundation::effects::ExecCtx<::foundation::effects::Test, Row<Effect::Test, Effect::IO>>;
static_assert(pinned.peek().extract() == 42);
static_assert(fixy::tier_of(pinned) == fixy::DetSafeTier_v::Pure);

// The alias types and the concept names must also compile outside a
// static_assert operand, where consteval-versus-constexpr accessor
// regressions and inline-body faults surface.  Nothing here can fail at
// run time; the value is that the bodies are instantiated at all.
void instantiate_every_alias_outside_an_assert() noexcept {
    [[maybe_unused]] constexpr bool pure_is_pure = fixy::IsPure<fixy::PureRow>;
    [[maybe_unused]] constexpr bool div_is_div = fixy::IsDiv<fixy::DivRow>;
    [[maybe_unused]] constexpr bool st_is_st = fixy::IsST<fixy::STRow>;
    [[maybe_unused]] constexpr bool all_is_all = fixy::IsAll<fixy::AllRow>;
    [[maybe_unused]] constexpr auto pure_size = ::foundation::effects::row_size(^^fixy::PureRow);
    [[maybe_unused]] constexpr auto all_size = ::foundation::effects::row_size(^^fixy::AllRow);

    static_assert(fixy::IsPure<fixy::PureRow> && fixy::IsAll<fixy::AllRow>);

    IoCtx const io_ctx{::foundation::effects::testing::test()};
    fixy::Pure<int> pure_value =
        fixy::mint_band<fixy::Pure<int>>(fixy::mint_det_safe_key(kTest), Computation<Row<>, int>{});
    fixy::Tot<Row<Effect::IO>, int> tot_value = fixy::mint_band<fixy::Tot<Row<Effect::IO>, int>>(
        fixy::mint_det_safe_key(kTest), Computation<Row<>, int>::mint_computation_in_ctx<Effect::IO>(io_ctx, 0));

    [[maybe_unused]] auto pure_tier = fixy::tier_of(pure_value);
    [[maybe_unused]] auto tot_tier = fixy::tier_of(tot_value);

    static_assert(std::is_same_v<decltype(pure_value), fixy::Pure<int>>);
    static_assert(std::is_same_v<decltype(tot_value), fixy::Tot<Row<Effect::IO>, int>>);
}

}  // namespace

int main() {
    instantiate_every_alias_outside_an_assert();

    volatile int raw = 5;
    const int seed = raw;

    PureInt pure =
        fixy::mint_band<PureInt>(fixy::mint_det_safe_key(kTest), Computation<Row<>, int>::mint_computation(seed));
    if (pure.peek().extract() != seed) {
        std::fprintf(stderr, "test_aliases: Pure<int> lost its value\n");
        return 1;
    }

    PureMove pure_move = fixy::mint_band<PureMove>(
        fixy::mint_det_safe_key(kTest), Computation<Row<>, MoveOnlyValue>::mint_computation(MoveOnlyValue{seed}));
    MoveOnlyValue out = std::move(pure_move).consume().extract();
    if (out.v != seed) {
        std::fprintf(stderr, "test_aliases: Pure<MoveOnlyValue> lost its value\n");
        return 1;
    }

    IoCtx const io_ctx{::foundation::effects::testing::test()};
    TotIoMove tot_move = fixy::mint_band<TotIoMove>(
        fixy::mint_det_safe_key(kTest),
        Computation<Row<>, MoveOnlyValue>::mint_computation_in_ctx<Effect::IO>(io_ctx, MoveOnlyValue{seed}));
    auto relaxed = fixy::relax<fixy::DetSafeTier_v::PhiloxRng>(std::move(tot_move));
    if (fixy::tier_of(relaxed) != fixy::DetSafeTier_v::PhiloxRng) {
        std::fprintf(stderr, "test_aliases: relax of a Tot value did not move the tier\n");
        return 1;
    }
    if (std::move(relaxed).consume().run(io_ctx).v != seed) {
        std::fprintf(stderr, "test_aliases: Tot<IO, MoveOnlyValue> lost its value\n");
        return 1;
    }

    // A move-only payload widens to the widest row of the test context, and
    // leaves through run.  A value at the row of every atom has no exit.
    TestCtx const test_ctx{::foundation::effects::testing::test()};
    auto tot_test = fixy::mint_band<fixy::Tot<TestRow, std::unique_ptr<int>>>(
        fixy::mint_det_safe_key(kTest), Computation<Row<>, std::unique_ptr<int>>::mint_computation_in_ctx<Effect::IO>(
                                            io_ctx, std::make_unique<int>(seed))
                                            .template weaken<TestRow>());
    if (*tot_test.peek().run(test_ctx) != seed) {
        std::fprintf(stderr, "test_aliases: Tot<TestRow, unique_ptr<int>> lost its value\n");
        return 1;
    }
    return 0;
}
