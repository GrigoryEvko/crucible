// The compile-time checks of foundation/effects/Ctx.h.

#include <foundation/effects/Ctx.h>

#include <foundation/Lifetime.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

// An enum of the name of a level at global scope.  Its parent is the global
// namespace, which has no parent, so the test of the layer stops there.
enum class GateLevel : std::uint8_t {
};

namespace foundation::effects {

namespace detail::ctx_witnesses {

static_assert(std::is_same_v<HotFgCtx, Ctx<ctx_cap::Fg, Row<>>>);

static_assert(std::is_same_v<BgDrainCtx, Ctx<Bg, Row<Effect::Bg, Effect::Alloc>>>);

static_assert(std::is_same_v<BgCompileCtx, Ctx<Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO>>>);

static_assert(
    std::is_same_v<BgLoadCtx,
                   Ctx<Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>>>);

static_assert(std::is_same_v<BgObserveCtx, Ctx<Bg, Row<Effect::Bg, Effect::Nondet>>>);

static_assert(std::is_same_v<ColdInitCtx, Ctx<Init, Row<Effect::Init, Effect::Alloc, Effect::IO>>>);

static_assert(std::is_same_v<
              InitLoadCtx,
              Ctx<Init, Row<Effect::Init, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>>>);

static_assert(std::is_same_v<
              TestRunnerCtx,
              Ctx<Test, Row<Effect::Test, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>>>);

// The drain and compile rows hold no Nondet, so a stage under them reads
// no clock, pops no merge and receives from no peer.
static_assert(!row_contains(^^BgDrainCtx::row_type, Effect::Nondet));
static_assert(!row_contains(^^BgCompileCtx::row_type, Effect::Nondet));
static_assert(!row_contains(^^ColdInitCtx::row_type, Effect::Nondet));
static_assert(!row_contains(^^HotFgCtx::row_type, Effect::Nondet));

static_assert(sizeof(Ctx<>) == 1, "Both axes of Ctx are empty types, so the whole context must be 1 byte.");
static_assert(sizeof(FgWitness) == 1);
static_assert(sizeof(BgWitness) == 1);
static_assert(sizeof(BgIoWitness) == 1);
static_assert(sizeof(BgBlockWitness) == 1);
static_assert(sizeof(InitWitness) == 1);
static_assert(sizeof(InitBlockWitness) == 1);
static_assert(sizeof(TestWitnessCtx) == 1);

// A context that holds a capability source is evidence, so no route
// builds one without a constructor.  The background, init and test
// sources have no trivial constructor, so the copy of the context is not
// trivial either, and the one constructor that is not a copy takes a
// source.  std::bit_cast and std::start_lifetime_as then refuse the
// context.
template <class CtxT>
inline constexpr bool is_context_forgeable_v = std::is_trivially_copyable_v<CtxT> || std::is_implicit_lifetime_v<CtxT>;

static_assert(!is_context_forgeable_v<BgWitness> && !is_context_forgeable_v<BgBlockWitness>
                  && !is_context_forgeable_v<InitWitness> && !is_context_forgeable_v<InitBlockWitness>
                  && !is_context_forgeable_v<TestWitnessCtx>,
              "An execution context over Bg, Init or Test must have no trivial constructor, or std::bit_cast "
              "builds it from a byte and every ctx-bound gate admits the forged scope.");

// The foreground source keeps a trivial copy constructor, so that the
// hot path passes the context in no register.  That leaves it an
// implicit-lifetime type, and the annotation on the source is what the
// checked lifetime start refuses.  std::bit_cast is refused by the
// user-provided copy assignment, and the default constructor is gone.
static_assert(!std::is_trivially_copyable_v<FgWitness>,
              "The foreground context must not be trivially copyable, or std::bit_cast builds it from a byte.");
static_assert(std::is_trivially_copy_constructible_v<FgWitness>,
              "The foreground context must copy trivially, so that the hot path passes it for free.");
static_assert(!::foundation::lifetime::ImplicitLifetimeThroughout<FgWitness>
                  && !::foundation::lifetime::ImplicitLifetimeThroughout<ctx_cap::Fg>,
              "The checked lifetime start must refuse the foreground context and its source.");
static_assert(!std::is_default_constructible_v<FgWitness> && !std::is_default_constructible_v<ctx_cap::Fg>
                  && !std::is_default_constructible_v<detail::ctx_mint::fg_key>,
              "A foreground context is built from the key of the producer claim, never from nothing.");

// A branded foreground context obeys every rule of the unbranded one, and
// its source is built only by the claim of its brand.  It passes a gate
// that asks for no brand, and no gate of another brand.
struct BrandWitness {};
struct OtherBrandWitness {};
using BrandedFgWitness = Ctx<ctx_cap::BrandedFg<BrandWitness>, Row<>>;
using OtherBrandedFgWitness = Ctx<ctx_cap::BrandedFg<OtherBrandWitness>, Row<>>;
static_assert(IsCapType<ctx_cap::BrandedFg<BrandWitness>> && IsBrandedForeground<ctx_cap::BrandedFg<BrandWitness>>);
static_assert(!IsBrandedForeground<ctx_cap::Fg> && !IsBrandedForeground<Bg> && !IsBrandedForeground<int>);
static_assert(sizeof(BrandedFgWitness) == 1);
static_assert(std::is_same_v<cap_permitted_row_t<ctx_cap::BrandedFg<BrandWitness>>, Row<>>);
static_assert(!std::is_copy_constructible_v<BrandedFgWitness> && !std::is_move_constructible_v<BrandedFgWitness>
                  && !std::is_copy_assignable_v<BrandedFgWitness> && !std::is_move_assignable_v<BrandedFgWitness>,
              "A branded foreground context must have no copy and no move, or a by-value capture or a thread "
              "argument takes it to a thread that holds no claim.");
static_assert(!std::is_trivially_copyable_v<BrandedFgWitness>
                  && !std::is_trivially_copyable_v<ctx_cap::BrandedFg<BrandWitness>>,
              "A branded foreground context must not be trivially copyable, or std::bit_cast builds it from a byte.");
static_assert(!std::is_constructible_v<BrandedFgWitness, detail::ctx_mint::fg_key>,
              "Only a producer claim and the test witness build a branded context from the key.");
static_assert(!::foundation::lifetime::ImplicitLifetimeThroughout<BrandedFgWitness>
                  && !::foundation::lifetime::ImplicitLifetimeThroughout<ctx_cap::BrandedFg<BrandWitness>>,
              "The checked lifetime start must refuse the branded foreground context and its source.");
static_assert(!std::is_default_constructible_v<BrandedFgWitness>
                  && !std::is_default_constructible_v<ctx_cap::BrandedFg<BrandWitness>>
                  && !std::is_constructible_v<ctx_cap::BrandedFg<BrandWitness>, detail::ctx_mint::fg_key>,
              "A branded source is built only by the claim of its brand.");
static_assert(!std::is_constructible_v<FgWitness, BrandedFgWitness>,
              "No route forgets a brand.  Any translation unit can declare a brand and hold its claim, so a "
              "context with no brand names no single-producer state and is not evidence.");
static_assert(!std::is_constructible_v<BrandedFgWitness, FgWitness>, "No route adds a brand to a context.");
static_assert(!std::is_constructible_v<OtherBrandedFgWitness, BrandedFgWitness>,
              "A context of one brand passes no gate of another brand.");
static_assert(!std::is_default_constructible_v<host::ProducerClaim<BrandWitness>>,
              "Only the brand builds its producer claim.");
static_assert(!std::is_trivially_copyable_v<host::ProducerClaim<BrandWitness>>
                  && !std::is_implicit_lifetime_v<host::ProducerClaim<BrandWitness>>,
              "No producer claim is built from bytes or started over a buffer.");
static_assert(!std::is_constructible_v<ctx_cap::Fg, const ctx_cap::BrandedFg<BrandWitness>&>,
              "A branded source does not become the unbranded source.");
// A producer claim belongs to the thread that holds it, and so does each
// state that holds one: neither moves to another thread or takes the write of
// another thread.
struct HoldsAClaim {
    host::ProducerClaim<BrandWitness> claim;
};
static_assert(!::foundation::transfer::Sendable<host::ProducerClaim<BrandWitness>>
                  && !::foundation::transfer::Synchronized<host::ProducerClaim<BrandWitness>>,
              "A producer claim moves to no other thread and takes no write of another thread.");
static_assert(!::foundation::transfer::Sendable<HoldsAClaim> && !::foundation::transfer::Synchronized<HoldsAClaim>,
              "A state that holds a producer claim moves to no other thread.");

// Every axis defaults to the claim-nothing end of its range.
static_assert(std::is_same_v<typename Ctx<>::cap_type, ctx_cap::Fg>);
static_assert(std::is_same_v<typename Ctx<>::row_type, Row<>>);

using BgVariantA = Ctx<Bg, Row<Effect::Bg>>;
using BgVariantB = Ctx<Bg, Row<Effect::Bg, Effect::IO>>;
static_assert(!std::is_same_v<BgVariantA, BgVariantB>, "Two contexts that differ in row must be distinct types");

static_assert(is_cap_type_v<ctx_cap::Fg>);
static_assert(is_cap_type_v<Bg>);
static_assert(is_cap_type_v<Init>);
static_assert(is_cap_type_v<Test>);
static_assert(!is_cap_type_v<int>);
static_assert(!is_cap_type_v<void*>);

static_assert(is_effect_row(^^Row<>));
static_assert(is_effect_row(^^Row<Effect::Bg, Effect::Alloc>));
static_assert(!is_effect_row(^^int));
static_assert(is_effect_row(^^Row<> const));
static_assert(is_effect_row(^^Row<>&));
static_assert(is_effect_row(^^Row<Effect::Bg> const&));
static_assert(is_effect_row(^^Row<Effect::Bg>&&));
static_assert(!is_effect_row(^^int const&));
static_assert(IsEffectRow<Row<Effect::Bg> const&>);
static_assert(IsEffectRow<Row<Effect::Bg>&&>);

static_assert(std::is_same_v<cap_permitted_row_t<ctx_cap::Fg>, Row<>>);
static_assert(std::is_same_v<cap_permitted_row_t<Bg>,
                             Row<Effect::Bg, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>>);
static_assert(std::is_same_v<cap_permitted_row_t<Init>,
                             Row<Effect::Init, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>>);
static_assert(std::is_same_v<cap_permitted_row_t<Test>,
                             Row<Effect::Test, Effect::Alloc, Effect::IO, Effect::Block, Effect::Nondet, Effect::Div>>);

// The witnesses already satisfy this, or their own declarations would
// have failed.  Restating it here catches a later rewrite.
static_assert(Subrow<typename FgWitness::row_type, cap_permitted_row_t<typename FgWitness::cap_type>>);
static_assert(Subrow<typename BgWitness::row_type, cap_permitted_row_t<typename BgWitness::cap_type>>);
static_assert(Subrow<typename BgIoWitness::row_type, cap_permitted_row_t<typename BgIoWitness::cap_type>>);
static_assert(Subrow<typename InitWitness::row_type, cap_permitted_row_t<typename InitWitness::cap_type>>);
static_assert(Subrow<typename InitBlockWitness::row_type, cap_permitted_row_t<typename InitBlockWitness::cap_type>>);
static_assert(Subrow<typename TestWitnessCtx::row_type, cap_permitted_row_t<typename TestWitnessCtx::cap_type>>);

static_assert(!WellFormedCtx<ctx_cap::Fg, Row<Effect::Bg>>,
              "A foreground source permits the empty row only; a context claiming Bg on it is ill-formed.");
static_assert(!WellFormedCtx<ctx_cap::Fg, Row<Effect::Block>>,
              "A foreground source never permits Block, so the hot path cannot claim it.");
static_assert(WellFormedCtx<Init, Row<Effect::Init, Effect::Block>>,
              "An init source permits Block, because process startup waits in the kernel.");
static_assert(!WellFormedCtx<Init, Row<Effect::Bg>>, "An init source cannot stand in for a background one.");
static_assert(!WellFormedCtx<Test, Row<Effect::Bg>>, "A test source cannot stand in for a background one.");
static_assert(!WellFormedCtx<int, Row<>>);

static_assert(IsCtx<FgWitness>);
static_assert(IsCtx<BgWitness>);
static_assert(!IsCtx<int>);
static_assert(!IsCtx<Bg>);
static_assert(IsCtx<FgWitness const>);
static_assert(IsCtx<FgWitness&>);
static_assert(IsCtx<FgWitness const&>);
static_assert(IsCtx<FgWitness&&>);
static_assert(IsCtx<BgWitness const&>);
static_assert(!IsCtx<int const&>);
static_assert(!IsCtx<Bg const&>);
static_assert(is_ctx(^^FgWitness) && !is_ctx(^^int));

static_assert(std::is_same_v<cap_type_of_t<BgWitness>, Bg>);
static_assert(std::is_same_v<row_type_of_t<BgWitness>, Row<Effect::Bg, Effect::Alloc>>);
static_assert(std::is_same_v<row_type_of_t<HotFgCtx>, Row<>>);
static_assert(std::is_same_v<row_type_of_t<BgCompileCtx>, Row<Effect::Bg, Effect::Alloc, Effect::IO>>);
static_assert(std::is_same_v<cap_type_of_t<ColdInitCtx>, Init>);
static_assert(std::is_same_v<cap_type_of_t<TestRunnerCtx>, Test>);

static_assert(std::is_same_v<ctx_cap::Bg, Bg>);
static_assert(std::is_same_v<ctx_cap::Init, Init>);
static_assert(std::is_same_v<ctx_cap::Test, Test>);

static_assert(CtxAdmits<FgWitness, Row<>>);
static_assert(!CtxAdmits<FgWitness, Row<Effect::Bg>>);
static_assert(CtxAdmits<BgWitness, Row<Effect::Bg>>);
static_assert(CtxAdmits<BgWitness, Row<Effect::Bg, Effect::Alloc>>);
static_assert(!CtxAdmits<BgWitness, Row<Effect::IO>>);
static_assert(CtxAdmits<BgIoWitness, Row<Effect::IO>>);
static_assert(CtxAdmits<TestWitnessCtx, Row<Effect::Block>>);

static_assert(CtxOwnsCapability<BgWitness, Effect::Bg>);
static_assert(CtxOwnsCapability<BgWitness, Effect::Alloc>);
static_assert(!CtxOwnsCapability<BgWitness, Effect::IO>);
static_assert(CtxOwnsCapability<BgIoWitness, Effect::IO>);
static_assert(!CtxOwnsCapability<FgWitness, Effect::Bg>);
static_assert(!CtxOwnsCapability<InitWitness, Effect::Block>);
static_assert(CtxOwnsCapability<InitLoadCtx, Effect::Block>);

static_assert(CtxOwnsAnyOf<BgWitness, Effect::Bg, Effect::IO>,
              "The disjunctive lift must accept a row that carries one of the named atoms.");
static_assert(CtxOwnsAnyOf<InitWitness, Effect::Bg, Effect::Init>);
static_assert(!CtxOwnsAnyOf<FgWitness, Effect::Bg, Effect::IO, Effect::Init>,
              "The disjunctive lift must reject an empty row.");
static_assert(!CtxOwnsAnyOf<BgWitness>, "The disjunctive lift over no atoms is false.");

static_assert(CtxOwnsAllOf<BgWitness, Effect::Bg, Effect::Alloc>,
              "The conjunctive lift must accept a row that carries every named atom.");
static_assert(!CtxOwnsAllOf<BgWitness, Effect::Bg, Effect::IO>,
              "The conjunctive lift must reject a row that is missing one of the named atoms.  Widening "
              "the row first is the way through.");
static_assert(CtxOwnsAllOf<BgWitness>, "The conjunctive lift over no atoms is true.");
static_assert(!CtxOwnsAllOf<FgWitness, Effect::Bg>,
              "The conjunctive lift must reject any non-empty pack against an empty row.");

// A one-atom lift must answer exactly what the single-atom concept
// answers, so that the two surfaces stay interchangeable.
static_assert(CtxOwnsAnyOf<BgWitness, Effect::Bg> == CtxOwnsCapability<BgWitness, Effect::Bg>);
static_assert(CtxOwnsAllOf<BgWitness, Effect::Bg> == CtxOwnsCapability<BgWitness, Effect::Bg>);

// The background witness claims two atoms and its source permits four.
// The row is the bound: the witness keeps its source, and it narrows its
// row but does not widen it.  A context whose row covers its source lends
// the source.
template <class CtxT>
concept LendsItsSource = requires(CtxT const& ctx) { ctx.cap(); };
template <class CtxT, class Row>
concept NarrowsTo = requires(CtxT const& ctx) { ctx.template in_row<Row>(); };

static_assert(!LendsItsSource<BgWitness> && !LendsItsSource<BgCompileCtx> && !LendsItsSource<InitWitness>);
static_assert(LendsItsSource<BgLoadCtx> && LendsItsSource<InitLoadCtx> && LendsItsSource<TestWitnessCtx>
              && LendsItsSource<FgWitness>);
static_assert(NarrowsTo<BgCompileCtx, Row<Effect::Bg, Effect::Alloc>> && NarrowsTo<BgWitness, Row<>>);
static_assert(!NarrowsTo<BgWitness, Row<Effect::Bg, Effect::Alloc, Effect::IO>>,
              "A context does not widen its row.  The atom it would add needs the source as evidence.");
static_assert(!NarrowsTo<InitWitness, Row<Effect::Init, Effect::Alloc, Effect::IO, Effect::Block>>);

// A gate that promises a pure caller reads the source.  The foreground
// sources permit no atom.  A narrowed context keeps its source, so a test,
// init or background context narrowed to the empty row still fails.
static_assert(CtxHasPureSource<FgWitness> && CtxHasPureSource<HotFgCtx> && CtxHasPureSource<BrandedFgWitness>);
static_assert(CtxHasPureSource<FgWitness const&>);
static_assert(!CtxHasPureSource<TestWitnessCtx> && !CtxHasPureSource<BgLoadCtx> && !CtxHasPureSource<InitLoadCtx>);
static_assert(!CtxHasPureSource<Ctx<Test, Row<>>> && !CtxHasPureSource<Ctx<Bg, Row<>>>
                  && !CtxHasPureSource<Ctx<Init, Row<>>>,
              "A narrowed row tells what the body does, not who the caller is.  The source of a test, an init "
              "step or a background stage permits atoms, so its narrowed context is no pure caller.");
static_assert(std::is_same_v<decltype(std::declval<TestWitnessCtx const&>().in_row<Row<>>()), Ctx<Test, Row<>>>,
              "in_row keeps the source.");
static_assert(!CtxHasPureSource<int>);

// The probe contexts of this header (the probe of a context door of
// foundation/Transfer.h).  A door template whose one parameter is a context
// reads as its specialization for the first probe context that substitutes.  The key proves add, and read is
// const.  read asks for the test atom, which only the third probe context
// owns.  The fixture neg_synchronized_context_door_writes_plain holds add with
// no key.
class[[= ::foundation::transfer::synchronized{}]] CountsInContext {
public:
    class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] Key final {
        Key() noexcept {}
        friend class CountsInContext;

    public:
        Key(Key const&) = delete("a key names the one holder of the count");
        Key& operator=(Key const&) = delete("a key names the one holder of the count");
        ~Key() = default;
    };

    CountsInContext() = default;
    CountsInContext(CountsInContext const&) = delete("a count of two threads does not copy");
    CountsInContext& operator=(CountsInContext const&) = delete("a count of two threads does not copy");

    template <class CtxT>
        requires CtxOwnsCapability<CtxT, Effect::Div>
    void add(CtxT const& /*ctx*/, Key& /*key*/) noexcept {
        ++count_;
    }
    template <class CtxT>
        requires CtxOwnsCapability<CtxT, Effect::Test>
    [[nodiscard]] int read(CtxT const& /*ctx*/) const noexcept {
        return count_;
    }

private:
    int count_ = 0;
};
static_assert(::foundation::transfer::Synchronized<CountsInContext>);
static_assert(::foundation::transfer::detail::specialize_door(^^CountsInContext::add,
                                                              ^^::foundation::transfer::door_probe_contexts)
                  != std::meta::info{}
              && ::foundation::transfer::detail::specialize_door(^^CountsInContext::read,
                                                                 ^^::foundation::transfer::door_probe_contexts)
                     != std::meta::info{});

// run_kernel refuses a kernel that can store a borrow outside its call, and
// admits the same kernel with a count.
template <class Kept>
struct KernelThatKeeps final {
    Kept& kept;
    template <class Call>
    void operator()(Call const& /*call*/) const noexcept {}
};
struct KernelCheckBrand final {};
static_assert(!IsKernelOf<KernelThatKeeps<::foundation::core::Option<::foundation::core::View<float const>>>,
                          KernelCheckBrand, ::foundation::core::kFpModeIeee>);
static_assert(IsKernelOf<KernelThatKeeps<int>, KernelCheckBrand, ::foundation::core::kFpModeIeee>);

// A kernel argument is no owner and holds none by value, also behind a
// reference.  A view, a pointer to an owner and a class that holds only views
// are arguments.
struct HoldsAnArray {
    ::foundation::core::HeapArray<float> values;
};
struct HoldsAView final {
    ::foundation::core::View<float const> values;
};
struct DerivesFromAHolder : HoldsAnArray {};
static_assert(!KernelArgument<::foundation::core::Box<int>>);
static_assert(!KernelArgument<::foundation::core::Box<int>&>);
static_assert(!KernelArgument<::foundation::core::Box<int> const&>);
static_assert(!KernelArgument<HoldsAnArray>);
static_assert(!KernelArgument<HoldsAnArray&&>);
static_assert(!KernelArgument<DerivesFromAHolder>);
static_assert(!KernelArgument<::foundation::core::Option<::foundation::core::Box<int>>>);
static_assert(KernelArgument<HoldsAView>);
static_assert(KernelArgument<::foundation::core::View<float const>>);
static_assert(KernelArgument<::foundation::core::Box<int>*>);
static_assert(KernelArgument<float>);

// The levels of the gates (the level of a gate).  The enum GateLevel of a
// layer namespace is a level.  An enum of that name in another namespace, an
// enum of another name and a number are no level.
namespace not_a_layer {
enum class GateLevel : std::uint8_t {
};
}  // namespace not_a_layer
enum class OtherLevel : std::uint8_t {
};
static_assert(IsGateLevel<::foundation::GateLevel>);
static_assert(!IsGateLevel<not_a_layer::GateLevel> && !IsGateLevel<OtherLevel> && !IsGateLevel<std::uint8_t>);
static_assert(!IsGateLevel<::GateLevel>, "an enum GateLevel at global scope is no level, and no hard error");
static_assert(GateLevelBelow<::foundation::GateLevel{2}, ::foundation::GateLevel{3}>
              && !GateLevelBelow<::foundation::GateLevel{3}, ::foundation::GateLevel{3}>
              && !GateLevelBelow<::foundation::GateLevel{3}, ::foundation::GateLevel{2}>);
static_assert(!GateLevelBelow<::foundation::GateLevel{1}, not_a_layer::GateLevel{2}>);

// A held source: the source of a context that holds a gate.  A nested hold
// keeps the rostered source and the deeper level.
inline constexpr ::foundation::GateLevel kLowLevel{1};
inline constexpr ::foundation::GateLevel kHighLevel{2};
using HeldLow = held_context_t<BgBlockWitness, kLowLevel>;
using HeldHigh = held_context_t<HeldLow, kHighLevel>;
static_assert(std::is_same_v<HeldLow, Ctx<ctx_cap::Held<Bg, kLowLevel>, BgBlockWitness::row_type>>);
static_assert(std::is_same_v<HeldHigh, Ctx<ctx_cap::Held<Bg, kHighLevel>, BgBlockWitness::row_type>>);
static_assert(IsCtx<HeldLow> && IsHeldSource<cap_type_of_t<HeldLow>> && IsCapType<ctx_cap::Held<Bg, kLowLevel>>);
static_assert(!IsHeldSource<Bg> && !IsHeldSource<cap_type_of_t<BgBlockWitness>>);
static_assert(std::is_same_v<cap_permitted_row_t<ctx_cap::Held<Bg, kLowLevel>>, cap_permitted_row_t<Bg>>);
static_assert(sizeof(HeldLow) == 1);

// A held context goes nowhere: no copy, no move, no bit copy, no start over
// bytes, and the public constructor of a context refuses a held source.
static_assert(!std::is_copy_constructible_v<HeldLow> && !std::is_move_constructible_v<HeldLow>
              && !std::is_copy_assignable_v<HeldLow> && !std::is_move_assignable_v<HeldLow>);
static_assert(!std::is_trivially_copyable_v<HeldLow> && !std::is_trivially_copyable_v<ctx_cap::Held<Bg, kLowLevel>>);
static_assert(!::foundation::lifetime::ImplicitLifetimeThroughout<HeldLow>);
static_assert(!std::is_constructible_v<HeldLow, ctx_cap::Held<Bg, kLowLevel> const&>
              && !std::is_constructible_v<ctx_cap::Held<Bg, kLowLevel>, Bg const&>);

// The row concepts read a held context as they read its context.
static_assert(CtxOwnsAllOf<HeldLow, Effect::Bg, Effect::Alloc, Effect::Block, Effect::Div>);
static_assert(!CtxHasPureSource<HeldLow> && LendsItsSource<HeldLow>);

// The order: a context holds a level below each gate that it may take.  A
// second hold of one level and a hold of a lower level after a higher one do
// not pass.  A context of a source that permits no atom holds no gate.
static_assert(CtxHoldsBelow<BgBlockWitness, kLowLevel> && CtxHoldsBelow<HeldLow, kHighLevel>);
static_assert(!CtxHoldsBelow<HeldLow, kLowLevel>, "a second hold of one level does not nest");
static_assert(!CtxHoldsBelow<HeldHigh, kLowLevel>, "a hold of a lower level after a higher one inverts the order");
static_assert(CtxMayHoldLevel<BgBlockWitness, kLowLevel> && CtxMayHoldLevel<HeldLow, kHighLevel>);
static_assert(!CtxMayHoldLevel<FgWitness, kLowLevel> && !CtxMayHoldLevel<int, kLowLevel>);

// A narrowed held context keeps its level.
static_assert(std::is_same_v<decltype(std::declval<HeldLow const&>().in_row<Row<Effect::Bg, Effect::Div>>()),
                             Ctx<ctx_cap::Held<Bg, kLowLevel>, Row<Effect::Bg, Effect::Div>>>);

// A thread source: the source of a context of one thread.  The context keeps
// the rostered source and the row of its parent, and names the brand.
struct ChildBrand {};
using MainBg = child_context_t<BgBlockWitness, main_thread>;
using MainChild = child_context_t<MainBg, ChildBrand>;
using HeldMain = held_context_t<MainBg, kLowLevel>;
static_assert(std::is_same_v<MainBg, Ctx<ctx_cap::OnThread<Bg, main_thread>, BgBlockWitness::row_type>>);
static_assert(std::is_same_v<MainChild, Ctx<ctx_cap::OnThread<Bg, ChildBrand>, BgBlockWitness::row_type>>);
static_assert(std::is_same_v<
              HeldMain, Ctx<ctx_cap::Held<ctx_cap::OnThread<Bg, main_thread>, kLowLevel>, BgBlockWitness::row_type>>);
static_assert(IsThreadSource<ctx_cap::OnThread<Bg, main_thread>> && !IsThreadSource<Bg>
              && !IsThreadSource<ctx_cap::Held<Bg, kLowLevel>> && !IsContext<ctx_cap::OnThread<Bg, ChildBrand>>);
static_assert(std::is_same_v<cap_permitted_row_t<ctx_cap::OnThread<Bg, ChildBrand>>, cap_permitted_row_t<Bg>>);
static_assert(sizeof(MainBg) == 1 && sizeof(HeldMain) == 1);

// The brand of each context: a bare source is the source of calling_thread,
// and a held context keeps the brand of its source.
static_assert(std::is_same_v<brand_of_t<BgBlockWitness>, calling_thread>);
static_assert(std::is_same_v<brand_of_t<HeldLow>, calling_thread>);
static_assert(std::is_same_v<brand_of_t<FgWitness>, calling_thread>);
static_assert(std::is_same_v<brand_of_t<MainBg>, main_thread>);
static_assert(std::is_same_v<brand_of_t<MainChild>, ChildBrand>);
static_assert(std::is_same_v<brand_of_t<HeldMain>, main_thread>);
static_assert(std::is_same_v<brand_of_t<Ctx<ctx_cap::BrandedFg<ChildBrand>, Row<>>>, ChildBrand>);
static_assert(CtxOfThread<MainBg, main_thread> && !CtxOfThread<MainBg, ChildBrand>);
static_assert(CtxOfThread<decltype(std::declval<MainBg const&>().in_row<Row<Effect::Bg>>()), main_thread>);

// Each brand other than calling_thread names one thread, and the testing door
// mints no context of calling_thread.
static_assert(SoleThreadBrand<main_thread> && SoleThreadBrand<ChildBrand> && !SoleThreadBrand<calling_thread>);
template <class Brand>
concept TestDoorMints = requires(BgBlockWitness const& ctx) { testing::on_thread<Brand>(ctx); };
static_assert(TestDoorMints<ChildBrand> && !TestDoorMints<calling_thread> && !TestDoorMints<main_thread>);

// The bare sources are the sources of calling_thread: none goes to another
// thread, and no thread source names calling_thread.
static_assert(!::foundation::transfer::Sendable<Bg> && !::foundation::transfer::Shareable<Bg>
              && !::foundation::transfer::Sendable<Init> && !::foundation::transfer::Sendable<Test>
              && !::foundation::transfer::Sendable<ctx_cap::Fg>);
static_assert(!::foundation::transfer::Sendable<BgBlockWitness> && !::foundation::transfer::Sendable<FgWitness>);

// The erase of the brand: a context of a named thread gives the context of
// calling_thread over its source, with its row or a narrower one.  No context
// converts to a named brand or to another source.  The fixture
// neg_held_thread_ctx_erases_nothing shows that a held context erases
// nothing.
static_assert(std::is_same_v<decltype(erase_thread(std::declval<MainBg const&>())), BgBlockWitness>
              && std::is_same_v<decltype(erase_thread<BgWitness::row_type>(std::declval<MainBg const&>())), BgWitness>);
static_assert(!std::is_constructible_v<BgBlockWitness, MainBg const&>
              && !std::is_convertible_v<MainBg const&, BgBlockWitness>
              && !std::is_constructible_v<MainBg, BgBlockWitness const&>
              && !std::is_constructible_v<child_context_t<BgWitness, ChildBrand>, BgWitness const&>);

// A held context of a thread holds a deeper gate, and it starts a child
// thread, which holds no gate.
static_assert(CtxMayHoldLevel<MainBg, kLowLevel> && CtxHoldsBelow<HeldMain, kHighLevel>
              && !CtxHoldsBelow<HeldMain, kLowLevel>);
static_assert(CtxGivesThreadContexts<BgBlockWitness> && CtxGivesThreadContexts<MainBg>
              && CtxGivesThreadContexts<HeldMain>);
static_assert(!CtxGivesThreadContexts<FgWitness> && !CtxGivesThreadContexts<int>);
static_assert(std::is_same_v<child_context_t<HeldMain, ChildBrand>, MainChild>);

// The context of one thread goes to no other thread, by value or by a
// reference to const.  A copy on its own thread is legal, but no bit copy
// builds one.  The thread source is no rostered source and converts to none.
// The one route to the bare source is the erase of the whole context above,
// on the thread of the context.
static_assert(!::foundation::transfer::Sendable<MainBg> && !::foundation::transfer::Shareable<MainBg>
              && !::foundation::transfer::SendableBeside<MainBg>);
static_assert(std::is_copy_constructible_v<MainBg> && !std::is_trivially_copyable_v<MainBg>);
static_assert(!std::is_base_of_v<Bg, ctx_cap::OnThread<Bg, ChildBrand>>
              && !std::is_convertible_v<ctx_cap::OnThread<Bg, ChildBrand> const&, Bg>);
static_assert(
    !std::is_constructible_v<BgBlockWitness, MainBg const&>
    && !std::is_constructible_v<BgBlockWitness, ctx_cap::OnThread<Bg, ChildBrand> const&>
    && !std::is_constructible_v<BgBlockWitness, ctx_cap::Held<ctx_cap::OnThread<Bg, ChildBrand>, kLowLevel> const&>);
static_assert(!std::is_constructible_v<ctx_cap::OnThread<Bg, ChildBrand>, Bg const&>);

// No source of a context and no context over one proves one owner thread.  Each thread can hold
// its own, so two threads with one each would write a cell of one proven value at the same time.
// A key with one holder, the control, is such a proof.  Each source states no_static_storage{},
// which says nothing about an owner thread, and no thread_bound{}.
class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] OneHolder final {
    OneHolder() noexcept {}

public:
    OneHolder(OneHolder const&) = delete("a key names the one holder of a cell");
    OneHolder& operator=(OneHolder const&) = delete("a key names the one holder of a cell");
    ~OneHolder() = default;
};
template <class Proof>
class[[= ::foundation::transfer::synchronized{}]] CellOfProof final {
    int value_ = 0;

public:
    using proof_type = Proof;
    CellOfProof() = default;
    CellOfProof(CellOfProof const&) = delete("a cell of two threads does not copy");
    CellOfProof& operator=(CellOfProof const&) = delete("a cell of two threads does not copy");
    ~CellOfProof() = default;
    void store(Proof const& /*proof*/, int value) noexcept { value_ = value; }
};
template <class Candidate>
inline constexpr bool is_taken_as_a_proof_v =
    ::foundation::transfer::detail::has_token_shape(std::meta::dealias(^^Candidate))
    || ::foundation::transfer::detail::is_door_token(std::meta::dealias(^^Candidate))
    || ::foundation::transfer::detail::is_proof_cell(^^CellOfProof<Candidate>)
    || ::foundation::transfer::detail::states(std::meta::dealias(^^Candidate), ^^::foundation::transfer::thread_bound);
static_assert(::foundation::transfer::detail::has_token_shape(^^OneHolder)
              && ::foundation::transfer::detail::is_door_token(^^OneHolder)
              && ::foundation::transfer::detail::is_proof_cell(^^CellOfProof<OneHolder>));
template <class Source, class CtxT>
inline constexpr bool is_source_of_each_thread_v =
    std::is_same_v<cap_type_of_t<CtxT>, Source> && !is_taken_as_a_proof_v<Source> && !is_taken_as_a_proof_v<CtxT>
    && ::foundation::transfer::detail::states(^^Source, ^^::foundation::transfer::no_static_storage)
    && !::foundation::transfer::Sendable<Source> && !::foundation::transfer::Shareable<Source>
    && !::foundation::transfer::SendableBeside<Source> && !::foundation::transfer::Synchronized<Source>;
static_assert(is_source_of_each_thread_v<Bg, BgBlockWitness> && is_source_of_each_thread_v<Init, InitBlockWitness>
              && is_source_of_each_thread_v<ctx_cap::Fg, FgWitness>
              && is_source_of_each_thread_v<ctx_cap::BrandedFg<BrandWitness>, BrandedFgWitness>);
static_assert(is_source_of_each_thread_v<ctx_cap::Held<Bg, kLowLevel>, HeldLow>
              && is_source_of_each_thread_v<ctx_cap::Held<Init, kLowLevel>, held_context_t<InitBlockWitness, kLowLevel>>
              && is_source_of_each_thread_v<ctx_cap::Held<ctx_cap::OnThread<Bg, main_thread>, kLowLevel>, HeldMain>);
static_assert(
    is_source_of_each_thread_v<ctx_cap::OnThread<Bg, main_thread>, MainBg>
    && is_source_of_each_thread_v<ctx_cap::OnThread<Bg, ChildBrand>, MainChild>
    && is_source_of_each_thread_v<ctx_cap::OnThread<Init, ChildBrand>, child_context_t<InitBlockWitness, ChildBrand>>);

}  // namespace detail::ctx_witnesses

}  // namespace foundation::effects
