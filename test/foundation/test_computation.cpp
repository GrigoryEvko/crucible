// Sentinel TU for Computation: both smoke tests, the size and wrapper
// pins, and the substrate view.

#include <foundation/Quarantine.h>
#include <foundation/algebra/GradedTrait.h>
#include <foundation/effects/Capability.h>
#include <foundation/effects/Computation.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/SharedPermission.h>

#include <type_traits>
#include <utility>

namespace {

namespace fa = ::foundation::algebra;
namespace fe = ::foundation::effects;
using fe::Effect;
using fe::Row;

// The authority for the substrate cells below.  It hands its key out,
// which an authority in production code never does.
struct test_authority {
    [[nodiscard]] static constexpr fa::grade_key<test_authority> key() noexcept {
        return fa::grade_key<test_authority>{};
    }
};

// A Computation is exactly its payload, whatever the row names, and it
// satisfies the wrapper contract through its Graded base.
static_assert(sizeof(fe::Computation<Row<Effect::Bg>, int>) == sizeof(int));
static_assert(sizeof(fe::Computation<Row<Effect::Alloc, Effect::IO, Effect::Block, Effect::Bg>, double>)
              == sizeof(double));
static_assert(fa::GradedWrapper<fe::Computation<Row<Effect::Bg>, int>>);
static_assert(fa::GradedWrapper<fe::Computation<Row<>, double>>);
static_assert(fa::IsGraded<fe::ComputationGraded<Row<Effect::Bg>, int>>);
static_assert(!fa::IsGraded<fe::Computation<Row<Effect::Bg>, int>>,
              "the derived class is not itself a Graded specialization; its graded_type is");
static_assert(std::is_base_of_v<fe::ComputationGraded<Row<Effect::Bg>, int>, fe::Computation<Row<Effect::Bg>, int>>);
static_assert(
    !std::is_convertible_v<fe::Computation<Row<Effect::Bg>, int>&, fe::ComputationGraded<Row<Effect::Bg>, int>&>,
    "the base is private, so no conversion reaches the substrate and its unchecked consume");
static_assert(fe::Computation<Row<Effect::Bg>, int>::modality == fa::ModalityKind::Relative);

// Only a row names a substrate.  A class, a bare atom or a plain type has
// no grade.  A request for one is a substitution failure, not a grade
// that means nothing.
template <typename R>
concept LiftsRowToGrade = requires { typename fe::ComputationGraded<R, int>; };

struct NotARow {};
static_assert(LiftsRowToGrade<Row<>> && LiftsRowToGrade<Row<Effect::Bg, Effect::IO>>);
static_assert(!LiftsRowToGrade<NotARow> && !LiftsRowToGrade<int> && !LiftsRowToGrade<Effect>);

// The contexts of the test door that witness an engaged row.
using BgCtx = fe::Ctx<fe::Bg, Row<Effect::Bg, Effect::Alloc>>;
using BgIoCtx = fe::Ctx<fe::Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO>>;

// An engaged row is built by the witnessed mint, and a member keeps or
// widens it.  Each scenario below runs during constant evaluation.
static_assert(
    [] consteval {
        BgCtx const ctx{fe::testing::bg()};
        auto bg = fe::Computation<Row<>, int>::mint_computation_in_ctx<Effect::Bg>(ctx, 7);
        return std::is_same_v<decltype(bg), fe::Computation<Row<Effect::Bg>, int>>;
    }(),
    "The witnessed mint at Effect::Bg did not produce a Computation at Row<Bg>.");

// The final read goes through run, because extract and the substrate view
// are gated off for a non-empty row.  The context of the read covers the
// widest row.
static_assert(
    [] consteval {
        BgCtx const ctx{fe::testing::bg()};
        BgIoCtx const io_ctx{fe::testing::bg()};
        auto bg = fe::Computation<Row<>, int>::mint_computation_in_ctx<Effect::Bg>(ctx, 13);
        auto wider = bg.template weaken<Row<Effect::Bg, Effect::Alloc>>();
        auto widest = wider.template weaken<Row<Effect::Bg, Effect::Alloc, Effect::IO>>();
        return widest.run(io_ctx) == 13;
    }(),
    "A chain of weaken calls through nested subrows did not preserve the inner value.");

static_assert(
    [] consteval {
        BgIoCtx const ctx{fe::testing::bg()};
        auto bg = fe::Computation<Row<>, int>::mint_computation_in_ctx<Effect::Bg>(ctx, 10);
        auto chained = bg.then(
            [&ctx](int x) { return fe::Computation<Row<>, int>::mint_computation_in_ctx<Effect::IO>(ctx, x + 1); });
        using Chained = decltype(chained);
        return fe::Subrow<Row<Effect::Bg>, Chained::row_type> && fe::Subrow<Row<Effect::IO>, Chained::row_type>
            && std::is_same_v<Chained::value_type, int> && chained.run(ctx) == 11;
    }(),
    "A bind must carry the effects of both sides into the result row.");

// The two rows below overlap, and the mutual subrow test is how the
// assertion says the union collapsed them into one.
static_assert(
    [] consteval {
        BgCtx const ctx{fe::testing::bg()};
        auto bg = fe::Computation<Row<>, int>::mint_computation_in_ctx<Effect::Bg>(ctx, 100);
        auto chained = std::move(bg).then(
            [&ctx](int x) { return fe::Computation<Row<>, int>::mint_computation_in_ctx<Effect::Bg>(ctx, x); });
        using Chained = decltype(chained);
        return fe::Subrow<Row<Effect::Bg>, Chained::row_type> && fe::Subrow<Chained::row_type, Row<Effect::Bg>>;
    }(),
    "A bind over two rows naming the same effect must absorb the duplicate.");

static_assert(
    [] consteval {
        auto pure = fe::Computation<Row<>, int>::mint_computation(77);
        auto g = std::move(pure).graded();
        using G = decltype(g);
        return std::is_same_v<G, fe::ComputationGraded<Row<>, int>> && g.peek() == 77;
    }(),
    "The rvalue graded accessor must move the substrate out at the matching specialization.");

// The rvalue run moves the payload of an engaged row out, into a context
// whose row covers it.
static_assert(
    [] consteval {
        BgCtx const ctx{fe::testing::bg()};
        auto engaged = fe::Computation<Row<>, int>::mint_computation_in_ctx<Effect::Bg>(ctx, 78);
        int const moved = std::move(engaged).run(ctx);
        return moved == 78;
    }(),
    "The rvalue run must move the payload of an engaged row out.");

// An engaged row has no substrate view, and it runs only in a context whose
// row covers it.
template <typename C>
concept HasGradedView = requires(C const& c) { c.graded(); };
template <typename C>
concept HasGradedMove = requires(C&& c) { std::move(c).graded(); };
template <typename C, typename CtxT>
concept RunsIn = requires(C const& c, CtxT const& ctx) { c.run(ctx); };
template <typename C, typename CtxT>
concept MovesOutIn = requires(C&& c, CtxT const& ctx) { std::move(c).run(ctx); };

using EngagedBg = fe::Computation<Row<Effect::Bg>, int>;
using EngagedBgIo = fe::Computation<Row<Effect::Bg, Effect::IO>, int>;
using FgCtx = fe::Ctx<fe::ctx_cap::Fg, Row<>>;
static_assert(!HasGradedView<EngagedBg> && !HasGradedMove<EngagedBg>);
static_assert(HasGradedView<fe::Computation<Row<>, int>> && HasGradedMove<fe::Computation<Row<>, int>>);
static_assert(RunsIn<EngagedBg, BgCtx> && MovesOutIn<EngagedBg, BgCtx>);
static_assert(!RunsIn<EngagedBg, FgCtx> && !MovesOutIn<EngagedBg, FgCtx>);
static_assert(!RunsIn<EngagedBgIo, BgCtx> && RunsIn<EngagedBgIo, BgIoCtx>);
static_assert(!RunsIn<fe::Computation<Row<Effect::Bg>, fe::Capability<Effect::IO, fe::Bg>>, BgIoCtx>,
              "A payload that conveys an authority does not leave through run either.");

// Drives every accessor with non-constant arguments, where inline-body
// and constant-evaluation regressions surface that the assertions in
// the check file of the header cannot see.
void computation_graded_runs_at_run_time() noexcept {
    using namespace ::foundation::effects;
    using G_pure = ComputationGraded<Row<>, int>;
    using G_bg = ComputationGraded<Row<Effect::Bg>, int>;

    int value_runtime = 42;
    G_pure pure{test_authority::key(), value_runtime, G_pure::grade_type{}};
    G_bg bg{test_authority::key(), value_runtime + 1, G_bg::grade_type{}};

    G_pure pure_zero{test_authority::key(), 0, G_pure::grade_type{}};
    G_pure pure_copy{pure};
    G_pure pure_moved{std::move(pure_copy)};

    [[maybe_unused]] int const& peeked = pure.peek();
    [[maybe_unused]] int moved = std::move(pure_zero).consume();
    [[maybe_unused]] auto grade = pure.grade();

    G_pure pure_a{test_authority::key(), 0, G_pure::grade_type{}};
    G_pure pure_b{test_authority::key(), 1, G_pure::grade_type{}};
    pure_a.peek_mut(test_authority::key()) = 7;
    pure_a.swap(pure_b);

    [[maybe_unused]] auto widened = std::move(bg).weaken(G_bg::grade_type{});

    G_pure pure_c{test_authority::key(), value_runtime, G_pure::grade_type{}};
    G_pure pure_d{test_authority::key(), value_runtime + 2, G_pure::grade_type{}};
    [[maybe_unused]] G_pure composed = pure_c.compose(pure_d);

    static_assert(!detail::computation_graded_caps::HasPeekMut<G_pure>);
    static_assert(detail::computation_graded_caps::HasWeaken<G_bg>);
    static_assert(!detail::computation_graded_caps::HasComonadExtract<G_pure>);
    static_assert(!detail::computation_graded_caps::HasRelMonadInject<G_bg>);
}

// Every operation is driven here with non-constant arguments.  The
// static_assert wall in the check file of the header only proves the
// constant-evaluated path, which does not exercise overload selection on
// real values.
void computation_runs_at_run_time() {
    using namespace ::foundation::effects;
    auto pure_lvalue = Computation<Row<>, int>::mint_computation(100);
    int read_lvalue = pure_lvalue.extract();
    int read_rvalue = std::move(pure_lvalue).extract();
    (void)read_lvalue;
    (void)read_rvalue;

    BgIoCtx const ctx{testing::bg()};
    auto bg_pure = Computation<Row<>, int>::mint_computation_in_ctx<Effect::Bg>(ctx, 200);
    static_assert(std::is_same_v<decltype(bg_pure), Computation<Row<Effect::Bg>, int>>);

    auto bg_widened_lvalue = bg_pure.template weaken<Row<Effect::Bg, Effect::Alloc>>();
    auto bg_widened_rvalue = std::move(bg_pure).template weaken<Row<Effect::Bg, Effect::IO>>();
    (void)bg_widened_lvalue;
    (void)bg_widened_rvalue;

    auto map_pure = Computation<Row<>, int>::mint_computation(7);
    auto map_lvalue = map_pure.map([](int x) { return x + 1; });
    auto map_rvalue = std::move(map_pure).map([](int x) { return x * 2; });
    (void)map_lvalue;
    (void)map_rvalue;

    auto then_pure = Computation<Row<>, int>::mint_computation(11);
    auto then_lvalue = then_pure.then(
        [&ctx](int x) { return Computation<Row<>, int>::mint_computation_in_ctx<Effect::Bg>(ctx, x + 100); });
    auto then_rvalue = std::move(then_pure).then(
        [&ctx](int x) { return Computation<Row<>, int>::mint_computation_in_ctx<Effect::IO>(ctx, x + 200); });
    static_assert(std::is_same_v<decltype(then_lvalue)::row_type, Row<Effect::Bg>>);
    static_assert(std::is_same_v<decltype(then_rvalue)::row_type, Row<Effect::IO>>);
    (void)then_lvalue;
    (void)then_rvalue;

    auto graded_lvalue_owner = Computation<Row<>, int>::mint_computation(555);
    auto const& g_view = graded_lvalue_owner.graded();
    [[maybe_unused]] int peeked = g_view.peek();

    auto graded_rvalue_owner = Computation<Row<>, int>::mint_computation(666);
    auto g_moved = std::move(graded_rvalue_owner).graded();
    [[maybe_unused]] int peeked_moved = g_moved.peek();

    auto run_lvalue_owner = Computation<Row<>, int>::mint_computation_in_ctx<Effect::Bg>(ctx, 777);
    [[maybe_unused]] int const& ran = run_lvalue_owner.run(ctx);

    auto run_rvalue_owner = Computation<Row<>, int>::mint_computation_in_ctx<Effect::Bg>(ctx, 888);
    [[maybe_unused]] int ran_moved = std::move(run_rvalue_owner).run(ctx);
}

// The authority relation, read over complete types.
//
// The check file of Computation.h pins the kinds that the header names.
// A permission token conveys an authority by its annotation, and the gate
// reads an annotation only on a complete class, so the cells of the two
// tokens are here, where Permission.h defines them.
namespace authority_relation {

namespace fp = ::foundation::permissions;

struct PureRegionTag {
    using permission_row = Row<>;
};

// Each enumerated kind is refused on its own.
static_assert(!fe::detail::extract_admits_payload_v<fe::Capability<Effect::IO, fe::Bg>>);
static_assert(!fe::detail::extract_admits_payload_v<fp::Permission<PureRegionTag>>);
static_assert(!fe::detail::extract_admits_payload_v<fp::SharedPermission<PureRegionTag>>);
static_assert(!fe::detail::extract_admits_payload_v<fe::detail::ctx_witnesses::BgWitness>);

// And inside a carrier whose own row is empty, which is the shape the
// two negative fixtures take.
static_assert(!fe::detail::extract_admits_payload_v<fe::Computation<Row<>, fe::Capability<Effect::IO, fe::Bg>>>);
static_assert(!fe::detail::extract_admits_payload_v<fe::Computation<Row<>, fp::Permission<PureRegionTag>>>);
static_assert(!fe::detail::extract_admits_payload_v<fe::Computation<Row<>, fe::detail::ctx_witnesses::BgWitness>>);

// The admitting direction, so the relation cannot be a blanket refusal.
// A blanket refusal would satisfy both negative fixtures and every
// assertion above.
struct PlainPayload {
    int value = 0;
};

static_assert(fe::detail::extract_admits_payload_v<PlainPayload>);
static_assert(fe::detail::extract_admits_payload_v<fe::Computation<Row<>, PlainPayload>>);
static_assert(
    requires(fe::Computation<Row<>, PlainPayload> const& c) { c.extract(); },
    "A payload that conveys no authority must still come out of a pure carrier.");

// A carrier that no list names conveys what it holds.  The walk over
// components reads a member, a base, the target of a pointer and an
// array element, and each of these holds a capability that no template
// argument names.
struct HoldsCapability {
    int tag = 0;
    fe::Capability<Effect::IO, fe::Bg> held;
};
struct DerivesCapability : fe::Capability<Effect::IO, fe::Bg> {};
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[walk-extract-gate]: the walk of the extract gate reads the target of a raw pointer member")
struct PointsAtCapability {
    fe::Capability<Effect::IO, fe::Bg>* held = nullptr;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
struct HoldsPermissionByReference {
    fp::Permission<PureRegionTag> const& held;
};
struct NestsTheHolder {
    HoldsCapability inner;
};
template <int N>
struct ValueTemplateHoldsCapability {
    fe::Capability<Effect::IO, fe::Bg> held;
};

static_assert(!fe::detail::extract_admits_payload_v<HoldsCapability>);
static_assert(!fe::detail::extract_admits_payload_v<DerivesCapability>);
static_assert(!fe::detail::extract_admits_payload_v<PointsAtCapability>);
static_assert(!fe::detail::extract_admits_payload_v<HoldsPermissionByReference>);
static_assert(!fe::detail::extract_admits_payload_v<NestsTheHolder>);
static_assert(!fe::detail::extract_admits_payload_v<HoldsCapability[2]>);
static_assert(!fe::detail::extract_admits_payload_v<fe::Computation<Row<>, HoldsCapability>>);
template <class T>
struct UnlistedCarrier {
    T held{};
};
template <int N, class T>
struct UnlistedValueCarrier {};

static_assert(!fe::detail::extract_admits_payload_v<UnlistedCarrier<fe::Capability<Effect::IO, fe::Bg>>>);
static_assert(!fe::detail::extract_admits_payload_v<UnlistedValueCarrier<3, fe::Capability<Effect::IO, fe::Bg>>>,
              "a template with a value parameter is still read for its type arguments");
static_assert(
    !fe::detail::extract_admits_payload_v<fe::Computation<Row<>, UnlistedCarrier<fe::Capability<Effect::IO, fe::Bg>>>>);
static_assert(fe::detail::extract_admits_payload_v<UnlistedCarrier<int>>);
static_assert(fe::detail::extract_admits_payload_v<UnlistedCarrier<fe::Computation<Row<>, int>>>);
static_assert(!fe::detail::extract_admits_payload_v<fe::Computation<Row<>, ValueTemplateHoldsCapability<1>>>,
              "the payload of a carrier is complete, so the walk reads its members even for a specialization "
              "whose arguments name nothing");

// The admitting direction for the same shapes, with no authority inside.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[holds-plain]: the walk of the extract gate reads the target of a raw pointer member")
struct HoldsPlain {
    PlainPayload inner;
    int* pointer = nullptr;
};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
static_assert(fe::detail::extract_admits_payload_v<HoldsPlain>);
static_assert(requires(fe::Computation<Row<>, HoldsPlain> const& c) { c.extract(); });

}  // namespace authority_relation

}  // namespace

int main() {
    computation_graded_runs_at_run_time();
    computation_runs_at_run_time();

    int value = 21;  // deliberately not constexpr
    auto pure = fe::Computation<Row<>, int>::mint_computation(value);
    auto doubled = pure.map([](int x) { return x * 2; });
    if (doubled.extract() != 42) return 1;

    // The context carries the capability it claims.
    fe::detail::ctx_witnesses::BgWitness bg_ctx{fe::testing::bg()};
    auto claimed = fe::Computation<Row<>, int>::mint_computation_in_ctx<Effect::Bg>(bg_ctx, value);
    auto wider = std::move(claimed).template weaken<Row<Effect::Bg, Effect::Alloc>>();
    if (wider.run(bg_ctx) != 21) return 2;
    if (wider.grade() != decltype(wider)::grade_type{}) return 3;

    // The admitting direction at run time, not only in the assertions.
    using Plain = authority_relation::PlainPayload;
    auto plain = fe::Computation<Row<>, Plain>::mint_computation(Plain{value});
    if (plain.extract().value != 21) return 4;
    return 0;
}
