// The compile-time checks of crucible/CrucibleContext.h.

#include <crucible/CrucibleContext.h>
#include <foundation/core/EndOrder.h>
#include <foundation/core/LendTable.h>

namespace crucible {

static_assert(::foundation::core::check_end_order<CrucibleContext>());

// The result of a dispatch is one word, so it comes back in one register.  Its
// word keeps the status of a matched step as the raw value, and it reads zero as
// a MATCH.
static_assert(sizeof(DispatchResult) == 8 && std::is_trivially_copyable_v<DispatchResult>);
static_assert(std::to_underlying(ReplayStatus::MATCH) == 0 && std::to_underlying(ReplayStatus::COMPLETE) != 0);

// The three results of a recorded op.
static_assert(DispatchResult::record().is_record() && !DispatchResult::record().is_compiled()
              && DispatchResult::record().status() == ReplayStatus::MATCH && !DispatchResult::record().enters_region()
              && DispatchResult::record().compiled().is_none());
static_assert(DispatchResult::record_into_region().is_record()
              && DispatchResult::record_into_region().status() == ReplayStatus::MATCH
              && DispatchResult::record_into_region().enters_region());
static_assert(DispatchResult::record_divergence().is_record()
              && DispatchResult::record_divergence().status() == ReplayStatus::DIVERGED
              && !DispatchResult::record_divergence().enters_region());

// A block of external slots holds its storage and its count, and a position
// of the list of a scope holds the block or no block in the same two words
// (the emptied niche of foundation/core/Owner.h).
static_assert(sizeof(ExternalBlock) == 16);
static_assert(sizeof(::fixy::Option<ExternalBlock>) == sizeof(ExternalBlock));

static_assert(
    sizeof(CrucibleContext) == 416,
    "CrucibleContext: 56 engine + 16 mode and iterations + 24 external reads + 48 external storages + 8 table + "
    "8 region + 88 pool + 16 guard + 8 divergences + 8 storage refusals + 120 result storages + 8 ops of the reads + "
    "8 use and pause = 416");

// The two doors of an activation give the reason of a refusal, and no bool.
static_assert(
    std::is_same_v<decltype(std::declval<CrucibleContext&>().activate(std::declval<HeldRegions::Holder const&>())),
                   ::fixy::Result<::fixy::Unit, ActivationRefusal>>);
static_assert(std::is_same_v<decltype(std::declval<CrucibleContext&>().switch_region(
                                 std::declval<RegionCache const&>(), std::declval<RegionCache::Slot>(), uint32_t{0})),
                             ::fixy::Result<::fixy::Unit, ActivationRefusal>>);
static_assert(std::is_same_v<std::underlying_type_t<ActivationRefusal>, std::uint8_t>);

// A context binds its table at its construction, and a temporary table binds
// to the deleted twin.
static_assert(std::is_constructible_v<CrucibleContext, ::foundation::effects::Alloc, HeldRegions&>);
static_assert(!std::is_constructible_v<CrucibleContext, ::foundation::effects::Alloc, HeldRegions&&>);
static_assert(!std::is_constructible_v<CrucibleContext, ::foundation::effects::Alloc>);
static_assert(std::is_constructible_v<CrucibleContext, ::foundation::effects::Alloc, HeldRegions&, ReplayUse>);
static_assert(!std::is_constructible_v<CrucibleContext, ::foundation::effects::Alloc, HeldRegions&&, ReplayUse>);

// A view must not outlive the frame that minted it, so storing one in a field
// would let it escape.
static_assert(::fixy::no_scoped_view_field_check<CrucibleContext>());

static_assert(sizeof(ForeignView) == 24, "ForeignView: 16 View + 4 slot + 4 pad = 24 bytes");
static_assert(sizeof(ExternalWindow) == 16, "ExternalWindow: 8 offset + 4 slot + 4 block = 16 bytes");

// The blocks of a scope have one owner.
static_assert(!std::is_copy_constructible_v<ExternalBlocks> && std::is_nothrow_move_constructible_v<ExternalBlocks>);

// The licence of with_foreign_views is one type, and no class derives from it.
struct OwnLicence final {};
static_assert(ForeignViewLicence<foreign_block_stays>);
static_assert(!ForeignViewLicence<foreign_block_stays const> && !ForeignViewLicence<foreign_block_stays&>
              && !ForeignViewLicence<OwnLicence> && !ForeignViewLicence<int>);
static_assert(std::is_final_v<foreign_block_stays>);

// The gate of the body of the compiled scope and of a scope of external slots,
// for a brand of this check in the place of the private brand of the key of a
// context.
struct CheckBrand final {};
using EmptyBody = decltype([](CompiledScope&) noexcept {});
using CountBody = decltype([](CompiledScope const& scope) noexcept { return scope.context().compiled_iterations(); });
using ThrowingBody = decltype([](CompiledScope&) {});
using PoolBody = decltype([](CompiledScope& scope) noexcept -> const PoolAllocator& { return scope.context().pool(); });
using AddressBody = decltype([](CompiledScope& scope) noexcept {
    return scope.resolve_slot_address(OutputPosition{0}, scope.backed_view().expect("the pool is backed"));
});
using ProofBody = decltype([](CompiledScope& scope) noexcept { return scope.backed_view(); });
struct KeyBody {
    ::foundation::core::LoanKey<CheckBrand>& key;
    void operator()(CompiledScope& /*scope*/) const noexcept {}
};
static_assert(CompiledBody<EmptyBody, CheckBrand>);
static_assert(CompiledBody<EmptyBody&, CheckBrand>);
static_assert(CompiledBody<CountBody, CheckBrand>);
static_assert(!CompiledBody<ThrowingBody, CheckBrand>, "a body of a scope must not throw past the drop of its slots");
static_assert(!CompiledBody<PoolBody, CheckBrand>, "a result must hold no borrow of the context");
static_assert(!CompiledBody<AddressBody, CheckBrand>,
              "an address of a slot leaves the replay only through the address doors of a mutable context");
static_assert(!CompiledBody<ProofBody, CheckBrand>, "the proof of a backed pool stays in its scope");
static_assert(!CompiledBody<KeyBody, CheckBrand>, "a body that reaches a key of the brand reaches a context");
static_assert(ExternalScopeBody<EmptyBody, CheckBrand> && !ExternalScopeBody<KeyBody, CheckBrand>);
static_assert(std::is_same_v<ExternalAnswer<EmptyBody>, ::fixy::Result<::fixy::Unit, ViewRefusal>>);
static_assert(std::is_same_v<CompiledAnswer<CountBody>, ::fixy::Option<uint64_t>>);

// The door of the compiled scope, with the private brand of the key of the
// context (the key of a context).  A body that reaches a context, also a
// second one or one by a reference to const, and a body that reaches an
// erased object open no scope.
// The decltype of the call needs no complete answer, so the check reads no Option and no open template behind it.
template <class Body>
concept OpensScope = requires(CrucibleContext& context, Body&& body) {
    sizeof(decltype(context.with_compiled(static_cast<Body&&>(body)))*);
};
struct ContextBody {
    CrucibleContext const& context;
    void operator()(CompiledScope& /*scope*/) const noexcept {}
};
struct ErasedBody {
    ::foundation::core::ErasedAddress hidden{};
    void operator()(CompiledScope& /*scope*/) const noexcept {}
};
static_assert(OpensScope<EmptyBody> && OpensScope<CountBody> && OpensScope<KeyBody>);
static_assert(!OpensScope<ContextBody>, "a body that reaches a context could change its mode or open a second scope");
static_assert(!OpensScope<ErasedBody>, "an erased object hides a context from the walk of the gate");

// The gate of the scope of the kernels has the same rules for its body.
template <class Body>
concept OpensKernels = requires(CrucibleContext& context, Body&& body) {
    sizeof(decltype(context.with_kernels(static_cast<Body&&>(body)))*);
};
using EmptyKernels = decltype([](KernelScope&) noexcept {});
using ThrowingKernels = decltype([](KernelScope&) {});
using ProofOfKernels = decltype([](KernelScope& kernels) noexcept { return kernels.compiled().backed_view(); });
struct ContextKernels {
    CrucibleContext const& context;
    void operator()(KernelScope& /*scope*/) const noexcept {}
};
struct ErasedKernels {
    ::foundation::core::ErasedAddress hidden{};
    void operator()(KernelScope& /*scope*/) const noexcept {}
};
static_assert(OpensKernels<EmptyKernels>);
static_assert(!OpensKernels<ThrowingKernels>, "a body of a scope must not throw past the drop of its slots");
static_assert(!OpensKernels<ProofOfKernels>, "the proof of a backed pool stays in its scope");
static_assert(!OpensKernels<ContextKernels>, "a body that reaches a context could change its mode");
static_assert(!OpensKernels<ErasedKernels>, "an erased object hides a context from the walk of the gate");

// The proof of the compared tensors comes only from the scope of the kernels, it stays in the
// body of the scope, and it costs no byte.
static_assert(ComparingScope<KernelScope> && !ComparingScope<CompiledScope> && !ComparingScope<KernelScope const>);
static_assert(!std::is_default_constructible_v<ComparedTensors> && !std::is_copy_constructible_v<ComparedTensors>
              && !std::is_move_constructible_v<ComparedTensors> && std::is_empty_v<ComparedTensors>);
static_assert(!std::is_copy_constructible_v<KernelScope> && !std::is_move_constructible_v<KernelScope>);

// Only a mutable name of a context reads an address of a slot.
template <class Context>
concept ReadsAddress = requires(Context&& context) {
    static_cast<Context&&>(context).read_slot_address(OutputPosition{0});
    static_cast<Context&&>(context).read_slot_address(InputPosition{0});
};
template <class Context>
concept BacksPool = requires(Context&& context) { static_cast<Context&&>(context).back_pool(); };
static_assert(BacksPool<CrucibleContext&> && !BacksPool<CrucibleContext const&> && !BacksPool<CrucibleContext&&>);
static_assert(ReadsAddress<CrucibleContext&>);
static_assert(!ReadsAddress<CrucibleContext const&> && !ReadsAddress<CrucibleContext&&>);

// The scope does not copy or move, and the key of a context costs no byte.
static_assert(!std::is_copy_constructible_v<CompiledScope> && !std::is_move_constructible_v<CompiledScope>);
static_assert(std::is_empty_v<::foundation::core::HolderKey<CrucibleContext>>);

// The lend row of the context (foundation/core/LendTable.h).  The context gives
// a reference to its pool, its engine and the holder of its lease out of a
// call, and the address of a slot, beside deactivate, activate and
// switch_region, which end the pool and the lease.  It lends its region only
// to the body of with_active_region.  So the row is open, and the kind
// stale-borrow of the plugin holds the route: a View of the pool read after
// deactivate does not compile.  The context states the mark of a keyed owner
// and no storage mark.
template <class Context>
concept GivesContextParts = requires(Context const& context) {
    context.pool();
    context.engine();
    context.active_lease();
};
template <class Context>
concept EndsContextPool = requires(Context& context) { context.deactivate(); };
static_assert(!::foundation::core::GivesBorrowOut<CrucibleContext> && GivesContextParts<CrucibleContext>
              && EndsContextPool<CrucibleContext>);
static_assert(::foundation::core::states_mark<CrucibleContext, ^^::foundation::core::loan_key_mark>);
static_assert(::foundation::core::holds_row<CrucibleContext>(::foundation::core::LendClass::gives_out,
                                                             ::foundation::core::StorageMark::bare,
                                                             ::foundation::core::LendStep::flow_kind,
                                                             ::foundation::core::LendRule::open));

}  // namespace crucible
