// The execution context, exercised as scenarios rather than as claims
// about the shipped type.
//
// Ctx.h keeps its static_assert wall, because each of those assertions
// reads a shipped concept or trait against the witness shapes.  This
// file holds the four things that construct a scenario: the promotion
// chain, the with_cap probe, the CanTakeInitCap concept, and the
// run-time body that drives every operation.

#include <foundation/effects/Ctx.h>

#include <type_traits>

namespace {

namespace fe = ::foundation::effects;
using fe::Effect;
using fe::Row;
using fe::detail::ctx_witnesses::BgIoWitness;
using fe::detail::ctx_witnesses::BgWitness;
using fe::detail::ctx_witnesses::FgWitness;
using fe::detail::ctx_witnesses::InitWitness;
using fe::detail::ctx_witnesses::TestWitnessCtx;

// The returned values carry no meaning.  What the calls prove is that
// the overloads resolve at all.
template <class CtxT>
    requires fe::CtxOwnsAnyOf<CtxT, Effect::Init, Effect::Bg>
[[nodiscard]] int needs_init_or_bg(CtxT const&) noexcept {
    return 42;
}

template <class CtxT>
    requires fe::CtxOwnsAllOf<CtxT, Effect::Bg, Effect::Alloc>
[[nodiscard]] int needs_bg_and_alloc(CtxT const&) noexcept {
    return 99;
}

// The rejection side asserts on the concept rather than on a call.  It
// is the same predicate the requires-clause consults.
static_assert(fe::CtxOwnsAnyOf<BgWitness, Effect::Init, Effect::Bg>);
static_assert(fe::CtxOwnsAnyOf<InitWitness, Effect::Init, Effect::Bg>);
static_assert(!fe::CtxOwnsAnyOf<FgWitness, Effect::Init, Effect::Bg>);
static_assert(fe::CtxOwnsAllOf<BgWitness, Effect::Bg, Effect::Alloc>);
static_assert(!fe::CtxOwnsAllOf<InitWitness, Effect::Bg, Effect::Alloc>);
static_assert(!fe::CtxOwnsAllOf<FgWitness, Effect::Bg>);

// A context is two empty axes and one byte.
static_assert(sizeof(fe::Ctx<fe::Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet>>) == 1);

template <class C, class R>
concept CanClaim = requires(C const& c) { c.template in_row<R>(); };
template <class C>
concept LendsItsSource = requires(C const& c) { c.cap(); };

// A promotion takes a real capability, and a row widens only from the
// source itself.  The foreground context and the source both come from
// the testing witnesses.  Production code takes the foreground context
// from the producer claim, and promotes with the capability its own mint
// returned.
consteval bool promotes_and_narrows() {
    auto const ctx0 = fe::testing::foreground();
    auto const ctx1 = ctx0.with_cap(fe::testing::bg());
    static_assert(std::is_same_v<typename decltype(ctx1)::cap_type, fe::Bg>);
    static_assert(std::is_same_v<typename decltype(ctx1)::row_type, Row<>>);

    // A context built from the source claims what the source permits, and
    // it narrows its row twice.
    fe::Ctx<fe::Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>> const ctx2{
        fe::testing::bg()};
    auto const ctx3 = ctx2.in_row<Row<Effect::Bg, Effect::Alloc, Effect::IO>>();
    static_assert(std::is_same_v<typename decltype(ctx3)::row_type, Row<Effect::Bg, Effect::Alloc, Effect::IO>>);
    static_assert(std::is_same_v<typename decltype(ctx3)::cap_type, fe::Bg>);

    auto const ctx4 = ctx3.in_row<Row<Effect::Bg, Effect::Alloc>>();
    static_assert(std::is_same_v<typename decltype(ctx4)::row_type, Row<Effect::Bg, Effect::Alloc>>);

    // A narrowed context does not widen back.  The atom it dropped needs the
    // source as evidence, and the narrowed context does not lend its source.
    static_assert(!CanClaim<decltype(ctx4), Row<Effect::Bg, Effect::Alloc, Effect::IO>>);
    static_assert(!CanClaim<decltype(ctx1), Row<Effect::Bg>>);
    static_assert(LendsItsSource<decltype(ctx2)> && !LendsItsSource<decltype(ctx3)> && !LendsItsSource<decltype(ctx4)>);

    // Every link of the chain is still one byte.
    return sizeof(ctx0) == 1 && sizeof(ctx1) == 1 && sizeof(ctx2) == 1 && sizeof(ctx3) == 1 && sizeof(ctx4) == 1;
}
static_assert(promotes_and_narrows());

// Promoting the empty row to a background capability is admitted.
// Moving a background row to an initialization capability is not, and
// would have to narrow the row first.
using PromotedToBg = decltype(fe::testing::foreground().with_cap(fe::testing::bg()));
static_assert(std::is_same_v<PromotedToBg::cap_type, fe::Bg>);
static_assert(std::is_same_v<PromotedToBg::row_type, Row<>>);

template <class C>
concept CanTakeInitCap = requires(C const& c) { c.with_cap(fe::testing::init()); };
static_assert(CanTakeInitCap<FgWitness>);
static_assert(!CanTakeInitCap<BgWitness>, "A row that names Bg cannot move under an Init source.");

// Every operation driven with non-constant arguments.  The
// static_assert walls only prove the constant-evaluated path.
void every_operation_runs_at_run_time() {
    // Each context is handed the capability it claims: a context is not
    // evidence of a capability, it carries one.  The foreground source
    // comes from the key of the producer claim, here the test door.
    FgWitness fg = fe::testing::foreground();
    // A copy of a held foreground context stays legal, and it is free.
    FgWitness fg_copy = fg;
    fg_copy = fg;
    BgWitness bg{fe::testing::bg()};
    [[maybe_unused]] BgIoWitness bg_io{fe::testing::bg()};
    [[maybe_unused]] InitWitness init{fe::testing::init()};
    [[maybe_unused]] TestWitnessCtx test_ctx{fe::testing::test()};

    [[maybe_unused]] auto s1 = sizeof(fg);
    [[maybe_unused]] auto s2 = sizeof(bg);

    // The capability member is reachable through the borrowing accessor,
    // from a context that claims every atom of it, and nowhere else.
    fe::Ctx<fe::Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>> load{
        fe::testing::bg()};
    [[maybe_unused]] fe::Bg const& held = load.cap();
    [[maybe_unused]] fe::cap::Alloc alloc_tag = held.alloc;

    auto narrowed = load.in_row<Row<Effect::Bg, Effect::Alloc, Effect::Block>>();
    static_assert(std::is_same_v<typename decltype(narrowed)::row_type, Row<Effect::Bg, Effect::Alloc, Effect::Block>>);
    [[maybe_unused]] auto s3 = sizeof(narrowed);
    [[maybe_unused]] BgWitness drain = bg.in_row<Row<Effect::Bg, Effect::Alloc>>();
}

// A context that holds gates of two levels, one after the other.  The held
// context keeps the row and the value atoms of its context, and a narrowed
// held context keeps its level.
inline constexpr ::foundation::GateLevel kOuterLevel{1};
inline constexpr ::foundation::GateLevel kInnerLevel{2};

[[nodiscard]] bool holds_levels_in_order() {
    fe::Ctx<fe::Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>> const load{
        fe::testing::bg()};
    auto const outer = fe::mint_held_context<kOuterLevel>(load);
    auto const inner = fe::mint_held_context<kInnerLevel>(outer);
    static_assert(decltype(inner)::cap_type::level == kInnerLevel);
    static_assert(!fe::CtxHoldsBelow<decltype(inner), kOuterLevel> && !fe::CtxHoldsBelow<decltype(inner), kInnerLevel>);
    [[maybe_unused]] fe::cap::Block const block = fe::extract_bare_from_ctx<Effect::Block>(inner);
    [[maybe_unused]] fe::cap::Alloc const alloc = inner.cap().alloc;
    auto const narrowed = inner.in_row<Row<Effect::Bg, Effect::Div>>();
    static_assert(decltype(narrowed)::cap_type::level == kInnerLevel);
    return sizeof(outer) == 1 && sizeof(inner) == 1 && sizeof(narrowed) == 1;
}

// The brand of the thread of a context of this test.
struct DriverThread {};

// A context of a thread of the brand DriverThread, and a thread context from
// a held one.  Each context that a thread context builds, a narrowed one, a
// held one and a thread one, names a brand, and each lends the value atoms of
// the parent.  The brand main_thread needs the proof of the thread, which no
// door of foundation gives (check::on_main_thread of fixy/check/Check.h).
[[nodiscard]] bool keeps_the_thread_brand() {
    fe::Ctx<fe::Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>> const load{
        fe::testing::bg()};
    auto const main_load = fe::testing::on_thread<DriverThread>(load);
    static_assert(fe::CtxOfThread<decltype(main_load), DriverThread>);
    auto const copied = main_load;
    auto const narrowed = copied.in_row<Row<Effect::Bg, Effect::Alloc>>();
    static_assert(fe::CtxOfThread<decltype(narrowed), DriverThread>);
    auto const held = fe::mint_held_context<kOuterLevel>(main_load);
    static_assert(fe::CtxOfThread<decltype(held), DriverThread>);
    auto const child = fe::testing::on_thread<DriverThread>(held);
    static_assert(std::is_same_v<decltype(child), decltype(main_load)>, "a thread context holds no gate");
    [[maybe_unused]] fe::cap::Block const block = fe::extract_bare_from_ctx<Effect::Block>(held);
    [[maybe_unused]] fe::cap::Alloc const alloc = fe::extract_bare_from_ctx<Effect::Alloc>(narrowed);
    [[maybe_unused]] fe::cap::IO const io = child.cap().io;
    // The erase drops the name of the thread: the context of calling_thread
    // over the same source, with the row of the context or a narrower one.
    auto const erased = fe::erase_thread<Row<Effect::Bg, Effect::Alloc>>(main_load);
    static_assert(fe::CtxOfThread<decltype(erased), fe::calling_thread>);
    [[maybe_unused]] fe::cap::Alloc const erased_alloc = fe::extract_bare_from_ctx<Effect::Alloc>(erased);
    return sizeof(main_load) == 1 && sizeof(narrowed) == 1 && sizeof(held) == 1 && sizeof(child) == 1
        && sizeof(erased) == 1;
}

}  // namespace

int main() {
    every_operation_runs_at_run_time();

    // Each context is handed the capability it claims.
    BgWitness bg{fe::testing::bg()};
    InitWitness init{fe::testing::init()};
    if (needs_init_or_bg(bg) != 42) return 1;
    if (needs_init_or_bg(init) != 42) return 2;
    if (needs_bg_and_alloc(bg) != 99) return 3;

    // The borrowed capability is the source's own member, not a copy.
    fe::Ctx<fe::Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>> load{
        fe::testing::bg()};
    fe::Bg const& held = load.cap();
    [[maybe_unused]] fe::cap::Block block = held.block;
    if (!holds_levels_in_order()) return 4;
    if (!keeps_the_thread_brand()) return 5;
    return 0;
}
