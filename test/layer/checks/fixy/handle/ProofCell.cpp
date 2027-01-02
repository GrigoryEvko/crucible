// The compile-time checks of fixy/handle/ProofCell.h.

#include <fixy/handle/ProofCell.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/Brand.h>
#include <foundation/core/BumpArena.h>
#include <foundation/effects/Ctx.h>

// A cell outside of the base with the shape and the marks of a ProofCell.  Nothing checks
// its doors, so the member check of a class reads it as a class of its own.
namespace proof_cell_caller {

struct[[= ::foundation::transfer::synchronized{}]][[= ::foundation::transfer::proven_cell{}]] CallerCell {
    int value = 0;
};

}  // namespace proof_cell_caller

namespace fixy::handle {

namespace detail::proof_cell_detail {

// A token of one thread that only its stage builds, as the proof of a stage
// of crucible/BackgroundThread.h is.
class ProbeStage;
class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] ProbeProof final {
    ProbeProof() noexcept {}
    friend class ProbeStage;

public:
    ProbeProof(ProbeProof const&) = delete("a proof names the one owner thread of the cell");
    ProbeProof& operator=(ProbeProof const&) = delete("a proof names the one owner thread of the cell");
    ~ProbeProof() {}
};

// A class with no annotation of a thread: no proof of a cell.
struct PlainToken {};

struct Counter {
    int count = 0;
};

using Cell = ProofCell<Counter, ProbeProof>;

static_assert(ThreadProof<ProbeProof>);
static_assert(!ThreadProof<PlainToken>);
static_assert(!ThreadProof<int>);
// Each thread can hold a source of a context and a context, so neither is the proof of a cell.
namespace eff = ::foundation::effects;
template <class CtxT>
inline constexpr bool proves_a_cell_v = ThreadProof<CtxT> || ThreadProof<eff::cap_type_of_t<CtxT>>;
struct ThreadBrand {};
using NamedCtx = eff::child_context_t<::fixy::BgLoadCtx, ThreadBrand>;
static_assert(!proves_a_cell_v<::fixy::BgLoadCtx> && !proves_a_cell_v<::fixy::InitLoadCtx>
              && !proves_a_cell_v<::fixy::HotFgCtx> && !proves_a_cell_v<NamedCtx>
              && !proves_a_cell_v<eff::Ctx<eff::ctx_cap::BrandedFg<ThreadBrand>, eff::Row<>>>
              && !proves_a_cell_v<eff::held_context_t<::fixy::BgLoadCtx, ::foundation::GateLevel{1}>>
              && !proves_a_cell_v<eff::held_context_t<NamedCtx, ::foundation::GateLevel{1}>>);
static_assert(!std::is_copy_constructible_v<Cell>);
static_assert(!std::is_move_constructible_v<Cell>);
static_assert(sizeof(Cell) == sizeof(Counter));

// The cell is Synchronized by its doors: the value is a plain private part,
// and each door takes the proof that proof_type ties to the cell.  It holds
// its value as its one member, so the member check of a class reads a member
// of the cell as its value, and a plain wrapper of one member is no such cell.
struct PlainWrapper {
    Counter value{};
};
static_assert(::foundation::transfer::Synchronized<Cell>);
static_assert(::foundation::transfer::detail::is_proof_cell(^^Cell));
static_assert(::foundation::core::detail::holds_one_proven_value_(^^Cell));

// A cell holds plain state of its owner thread, such as the lend count of an
// owning sum, because each door takes the proof of that thread (the plain
// state of a synchronized class of foundation/Transfer.h).
struct Owned {
    int value = 0;
    ~Owned() {}
};
using OwningCell = ProofCell<::fixy::Option<Owned>, ProbeProof>;
static_assert(::foundation::transfer::Synchronized<OwningCell>);
static_assert(::foundation::core::detail::proof_cell_value_(^^Cell) == ^^Counter);
static_assert(!::foundation::core::detail::holds_one_proven_value_(^^PlainWrapper));
static_assert(::foundation::core::detail::proof_cell_value_(^^PlainWrapper) == ^^PlainWrapper);
static_assert(!::foundation::core::detail::holds_one_proven_value_(^^::proof_cell_caller::CallerCell));

// A cell can hold the one arena of a member tag of its class, because the member check reads
// the member as the arena itself.  The read of the kept parts runs that check.
struct Stage {
    struct[[= ::foundation::brand::arena_member_brand{}]] Nodes final {};
    ProofCell<::foundation::core::BumpArena<Nodes>, ProbeProof> nodes;
};
static_assert(::foundation::core::detail::type_parts_v<Stage>.member_start == 0);

// A body that gives a value passes, and a body that gives a reference to the
// value or to a part of it does not.
static_assert(ProofCellBody<decltype([](Counter& held) noexcept { return held.count; }), Counter&>);
static_assert(!ProofCellBody<decltype([](Counter& held) noexcept -> int& { return held.count; }), Counter&>);
static_assert(
    !ProofCellBody<decltype([](Counter const& held) noexcept -> Counter const& { return held; }), Counter const&>);

// The direction of a store: a body that writes data of its caller into the
// value passes, and a body that writes a borrow of the value, or of a part of
// it, into an object that it captures does not.
struct MarkBrand {};
struct Mark {
    using brand_type = MarkBrand;
    int value = 0;
};
struct Marked {
    Mark mark{};
};
struct Outside {
    ::fixy::Option<::fixy::Ref<Mark, MarkBrand>> slot{};
};
inline void probe_store_direction() noexcept {
    Outside outside{};
    int count = 3;
    auto stores_into_value = [&count](Marked& held) noexcept { held.mark.value = count; };
    auto stores_part_outside = [&outside](Marked& held) noexcept {
        outside.slot = ::fixy::some(::fixy::to(held.mark));
    };
    static_assert(ProofCellBody<decltype(stores_into_value)&, Marked&>);
    static_assert(!ProofCellBody<decltype(stores_part_outside)&, Marked&>);
}

}  // namespace detail::proof_cell_detail

}  // namespace fixy::handle
