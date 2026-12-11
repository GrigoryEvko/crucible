// The compile-time checks of fixy/handle/ProofCell.h.

#include <fixy/handle/ProofCell.h>

#include <fixy/Core.h>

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
