// The compile-time checks of foundation/core/Atomic.h.

#include <foundation/core/Atomic.h>

#include <foundation/core/Verbs.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::atomic_checks {

enum class Phase : std::uint8_t {
    idle,
    busy
};
enum class WidePhase : std::uint64_t {
    idle,
    busy
};

struct Wrapped {
    int value = 0;
};

// Two words with no padding: one bit pattern for each value.
struct Pair {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};

// Six bytes of members and two bytes of padding.
struct Padded {
    std::uint32_t key = 0;
    std::uint16_t tag = 0;
};

struct NotDefaultConstructible {
    explicit constexpr NotDefaultConstructible(std::uint32_t initial) noexcept : value{initial} {}
    std::uint32_t value;
};

// The size of the value, and its alignment.
static_assert(sizeof(Atomic<std::uint64_t>) == 8 && alignof(Atomic<std::uint64_t>) == 8);
static_assert(sizeof(Atomic<std::uint32_t>) == 4 && alignof(Atomic<std::uint32_t>) == 4);
static_assert(sizeof(Atomic<std::uint8_t>) == 1);
static_assert(sizeof(Atomic<bool>) == 1);
static_assert(sizeof(Atomic<Phase>) == 1);
static_assert(sizeof(Atomic<WidePhase>) == 8 && alignof(Atomic<WidePhase>) == 8);
static_assert(sizeof(Atomic<Pair>) == 8 && alignof(Atomic<Pair>) == 8);
static_assert(sizeof(Atomic<Wrapped>) == 4 && alignof(Atomic<Wrapped>) == 4);
static_assert(sizeof(Tally) == 8 && alignof(Tally) == 8);
// The result of a compare-and-swap is the read value and one flag, so the
// ABI gives it back in two registers.
static_assert(sizeof(Result<Unit, CasRefusal<std::uint64_t>>) == 16);
static_assert(std::is_trivially_copyable_v<Result<Unit, CasRefusal<std::uint64_t>>>);

// One cache line for a small cell, and whole lines for a larger one.
static_assert(sizeof(CacheLine<Atomic<std::uint64_t>>) == 64 && alignof(CacheLine<Atomic<std::uint64_t>>) == 64);
static_assert(sizeof(CacheLine<Tally>) == 64);
static_assert(sizeof(CacheLine<std::uint8_t>) == 64);
struct NinetySixBytes {
    std::uint64_t word_0 = 0, word_1 = 0, word_2 = 0, word_3 = 0, word_4 = 0, word_5 = 0;
    std::uint64_t word_6 = 0, word_7 = 0, word_8 = 0, word_9 = 0, word_10 = 0, word_11 = 0;
};
static_assert(sizeof(NinetySixBytes) == 96 && sizeof(CacheLine<NinetySixBytes>) == 128);

// The address of a cell is its identity, so a cell does not move.
static_assert(!std::is_copy_constructible_v<Atomic<int>> && !std::is_move_constructible_v<Atomic<int>>);
static_assert(!std::is_copy_assignable_v<Atomic<int>> && !std::is_move_assignable_v<Atomic<int>>);
static_assert(!std::is_copy_constructible_v<Tally> && !std::is_move_constructible_v<Tally>);
static_assert(!std::is_copy_constructible_v<CacheLine<Atomic<int>>>);

// A value of the cell does not convert to a line, but an aggregate of lines
// takes {}, and each line of it starts with its cell value-initialized.
static_assert(!std::is_convertible_v<int, CacheLine<int>>);
struct TwoLines {
    CacheLine<int> first;
    CacheLine<int> second;
};
consteval bool lines_of_an_aggregate_start_at_zero() {
    TwoLines const lines{};
    return *lines.first == 0 && *lines.second == 0;
}
static_assert(lines_of_an_aggregate_start_at_zero());

// No operator and no conversion: each operation names its order.
static_assert(!std::is_convertible_v<Atomic<int>&, int>);
static_assert(!std::is_assignable_v<Atomic<int>&, int>);
template <class A>
concept Increments = requires(A& cell) { ++cell; };
static_assert(!Increments<Atomic<int>>);

// The value gate.
static_assert(AtomicValue<int> && AtomicValue<std::uint64_t> && AtomicValue<bool> && AtomicValue<Phase>);
static_assert(AtomicValue<Wrapped> && AtomicValue<Pair> && AtomicValue<int*>);
static_assert(AtomicValue<NotDefaultConstructible>);
static_assert(!AtomicValue<int const>);
static_assert(!AtomicValue<int volatile>);
static_assert(!AtomicValue<Padded>);
static_assert(!AtomicValue<float>);
static_assert(!AtomicValue<double>);
static_assert(!AtomicValue<int[2]>);
static_assert(!AtomicValue<int&>);

// A niche Option has the bytes of its payload and one bit pattern for each
// value, so a cell holds it as one word.  A plain Option holds a tag and
// padding, and the gate refuses it.
struct NicheSlot {
    std::uint32_t raw = 0;
    [[nodiscard]] static constexpr NicheSlot niche_empty(niche_key<NicheSlot> const&) noexcept {
        return NicheSlot{0xFFFFFFFFu};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<NicheSlot> const&) const noexcept {
        return raw == 0xFFFFFFFFu;
    }
};
static_assert(AtomicValue<Option<NicheSlot>>);
static_assert(sizeof(Atomic<Option<NicheSlot>>) == 4 && alignof(Atomic<Option<NicheSlot>>) == 4);
static_assert(!AtomicValue<Option<std::uint32_t>> && !AtomicValue<Option<std::uint64_t>>);

// A value with no default constructor gives a cell with no default
// constructor, and the cell never holds bits that no constructor made.
static_assert(!std::is_default_constructible_v<Atomic<NotDefaultConstructible>>);
static_assert(std::is_default_constructible_v<Atomic<Pair>>);

// A cell of a class value holds the bits of the value, and the constructor
// works in a constant evaluation, so a constinit cell needs no dynamic
// initialization.
[[nodiscard]] consteval bool builds_in_a_constant_evaluation() noexcept {
    Atomic<Pair> const pair_cell{Pair{3, 4}};
    Atomic<Pair> const default_cell{};
    Atomic<int*> const pointer_cell{nullptr};
    Atomic<Option<NicheSlot>> const empty_option_cell{};
    Atomic<Option<NicheSlot>> const full_option_cell{Option<NicheSlot>::some(NicheSlot{5})};
    static_cast<void>(pair_cell);
    static_cast<void>(default_cell);
    static_cast<void>(pointer_cell);
    static_cast<void>(empty_option_cell);
    static_cast<void>(full_option_cell);
    return true;
}
static_assert(builds_in_a_constant_evaluation());

// The arithmetic steps an integer, and not a bool or an enum.  A bitwise
// operation takes an unsigned integer.
template <class A>
concept Adds = requires(A& cell) { cell.fetch_add_acq_rel(typename A::value_type{}); };
template <class A>
concept Subtracts = requires(A& cell) { cell.fetch_sub_acq_rel(typename A::value_type{}); };
template <class A>
concept Bounds = requires(A& cell) {
    cell.fetch_max_acq_rel(typename A::value_type{});
    cell.fetch_min_acq_rel(typename A::value_type{});
};
template <class A>
concept SetsBits = requires(A& cell) {
    cell.fetch_or_acq_rel(typename A::value_type{});
    cell.fetch_and_acq_rel(typename A::value_type{});
};
template <class A>
concept Exchanges = requires(A& cell) { cell.exchange_acq_rel(typename A::value_type{}); };
static_assert(Adds<Atomic<int>> && Adds<Atomic<std::uint64_t>>);
static_assert(!Adds<Atomic<bool>> && !Adds<Atomic<Phase>> && !Adds<Atomic<Pair>>);
static_assert(Subtracts<Atomic<int>> && !Subtracts<Atomic<bool>> && !Subtracts<Atomic<Phase>>);
static_assert(Bounds<Atomic<std::int64_t>> && Bounds<Atomic<std::uint8_t>>);
static_assert(!Bounds<Atomic<bool>> && !Bounds<Atomic<Phase>> && !Bounds<Atomic<Pair>>);
static_assert(SetsBits<Atomic<std::uint32_t>> && SetsBits<Atomic<std::uint8_t>>);
static_assert(!SetsBits<Atomic<int>> && !SetsBits<Atomic<bool>> && !SetsBits<Atomic<Phase>>);
static_assert(Exchanges<Atomic<int>> && Exchanges<Atomic<bool>> && Exchanges<Atomic<Phase>> && Exchanges<Atomic<Pair>>);

// The weak compare-and-swap takes each value, as the strong form does.  The
// xor of bits takes an unsigned integer, as the other bitwise operations do.
template <class A>
concept SwapsWeak = requires(A& cell) { cell.cas_weak_acq_rel(typename A::value_type{}, typename A::value_type{}); };
template <class A>
concept FlipsBits = requires(A& cell) { cell.fetch_xor_acq_rel(typename A::value_type{}); };
static_assert(SwapsWeak<Atomic<int>> && SwapsWeak<Atomic<bool>> && SwapsWeak<Atomic<Phase>> && SwapsWeak<Atomic<Pair>>);
static_assert(FlipsBits<Atomic<std::uint32_t>> && FlipsBits<Atomic<std::uint8_t>>);
static_assert(!FlipsBits<Atomic<int>> && !FlipsBits<Atomic<bool>> && !FlipsBits<Atomic<Phase>>);

// A CacheLine always holds its cell, so the dereference borrows it from an
// lvalue.  A borrow of a temporary CacheLine is refused.  No member named
// get borrows with no key.
template <class C>
concept DereferencesTemporary = requires(C&& line) { *static_cast<C&&>(line); };
template <class C>
concept ArrowsTemporary = requires(C&& line) { static_cast<C&&>(line).operator->(); };
template <class C>
concept HasGet = requires(C& line) { line.get(); };
static_assert(std::is_same_v<decltype(*std::declval<CacheLine<int>&>()), int&>);
static_assert(std::is_same_v<decltype(*std::declval<CacheLine<int> const&>()), int const&>);
static_assert(std::is_same_v<decltype(std::declval<CacheLine<int>&>().operator->()), int*>);
static_assert(std::is_same_v<decltype(std::declval<CacheLine<int> const&>().operator->()), int const*>);
static_assert(!DereferencesTemporary<CacheLine<int>> && !DereferencesTemporary<CacheLine<int> const>);
static_assert(!ArrowsTemporary<CacheLine<int>> && !ArrowsTemporary<CacheLine<int> const>);
static_assert(!HasGet<CacheLine<int>> && !HasGet<CacheLine<int> const>);

// The closed surface of the family (plan section 10.2, item 9).  The list
// holds the names of the family of plan section 11.6, value_type and
// observed of main, and brand_type, the member that foundation/Brand.h reads.
// kept_contents is the fact that a proof of a wait reads.
// The four members of the reader belong to each specialization of
// atomic_word, and the list names them for the reader and the members of the
// word protocol of a class.
inline constexpr TextView atomic_names{
    "Atomic AtomicValue AtomicCount AtomicBits AtomicWordProtocol CasRefusal Counter SoleWriter CacheLine Tally "
    "atomic_word atomic_word_key load_acquire store_release exchange_acq_rel cas_acq_rel cas_weak_acq_rel "
    "fetch_add_acq_rel fetch_sub_acq_rel fetch_or_acq_rel fetch_and_acq_rel fetch_xor_acq_rel fetch_max_acq_rel "
    "fetch_min_acq_rel fetch_add_relaxed fetch_sub_relaxed fetch_max_relaxed fetch_min_relaxed load_owned add read "
    "value_type observed brand_type word_type empty_word to_word from_word atomic_word_type to_atomic_word "
    "from_atomic_word atomic_empty_word is_atomic_word_of_niche is_niche_voucher cas_seq_cst CasLost "
    "ThreadClaim Seed ThreadIdentity calling_thread_identity load_seed value reload cas_weak_relaxed "
    "is_held_by_caller "
    "try_claim_by_caller release_by_caller load_relaxed SoleFiller fill take kept_contents"};
CRUCIBLE_CLOSED_SURFACE(atomic_names, Atomic<int>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, Atomic<std::uint64_t>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, Atomic<Pair>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, Atomic<Phase>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, Atomic<Option<NicheSlot>>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, sole_writer_key);
CRUCIBLE_CLOSED_SURFACE(atomic_names, CasRefusal<int>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, Tally);
CRUCIBLE_CLOSED_SURFACE(atomic_names, Counter);
CRUCIBLE_CLOSED_SURFACE(atomic_names, Atomic<std::uint64_t, Counter>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, Atomic<std::uint64_t, Counter>::Seed);
CRUCIBLE_CLOSED_SURFACE(atomic_names, Atomic<ThreadIdentity, ThreadClaim>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, CasLost);
CRUCIBLE_CLOSED_SURFACE(atomic_names, ThreadClaim);
CRUCIBLE_CLOSED_SURFACE(atomic_names, CacheLine<int>, DereferenceProtocol);
CRUCIBLE_CLOSED_SURFACE(atomic_names, CacheLine<Atomic<std::uint64_t>>, DereferenceProtocol);
CRUCIBLE_CLOSED_SURFACE(atomic_names, CacheLine<Tally>, DereferenceProtocol);

// The writer of a cell of one writer.  A role is an empty class, and the
// mint takes the role and no other template argument.
struct HeadRole {};
struct TailRole {};
struct NotEmptyRole {
    int field = 0;
};
static_assert(SoleWriterRole<HeadRole> && !SoleWriterRole<HeadRole const> && !SoleWriterRole<int>);
static_assert(!SoleWriterRole<NotEmptyRole>);
static_assert(SoleWriterMint<HeadRole> && !SoleWriterMint<HeadRole, TailRole> && !SoleWriterMint<int>);
static_assert(!std::is_default_constructible_v<sole_writer_key>);

// Each write takes the proof of the writer of the cell, and only that
// proof.  Each thread reads with acquire order, and only the writer reads
// with no order.  The cell has no read-modify-write operation.
template <class Cell, class Writer>
concept StoresWith =
    requires(Cell& cell, Writer const& writer) { cell.store_release(writer, typename Cell::value_type{}); };
template <class Cell, class Writer>
concept LoadsOwnedWith = requires(Cell const& cell, Writer const& writer) { cell.load_owned(writer); };
template <class Cell>
concept StoresWithoutProof = requires(Cell& cell) { cell.store_release(typename Cell::value_type{}); };
template <class Cell>
concept LoadsAcquire = requires(Cell const& cell) { cell.load_acquire(); };
template <class Cell>
concept Swaps = requires(Cell& cell) { cell.cas_acq_rel(typename Cell::value_type{}, typename Cell::value_type{}); };

// A count adds with relaxed order and reads with acquire order.  It has no
// store and no step with release order, so no thread publishes data through
// it.  No other cell adds with relaxed order.
template <class A>
concept AddsRelaxed = requires(A& cell) {
    cell.fetch_add_relaxed(typename A::value_type{});
    cell.fetch_sub_relaxed(typename A::value_type{});
    cell.fetch_max_relaxed(typename A::value_type{});
    cell.fetch_min_relaxed(typename A::value_type{});
};
static_assert(AddsRelaxed<Atomic<std::uint64_t, Counter>> && AddsRelaxed<Atomic<std::int32_t, Counter>>);
static_assert(AddsRelaxed<Atomic<std::uint8_t, Counter>> && !AddsRelaxed<Atomic<std::uint64_t>>);
static_assert(LoadsAcquire<Atomic<std::uint64_t, Counter>>);
static_assert(!StoresWithoutProof<Atomic<std::uint64_t, Counter>> && !Swaps<Atomic<std::uint64_t, Counter>>);
static_assert(!Adds<Atomic<std::uint64_t, Counter>> && !Exchanges<Atomic<std::uint64_t, Counter>>);
static_assert(!SwapsWeak<Atomic<std::uint64_t, Counter>> && !SetsBits<Atomic<std::uint64_t, Counter>>);
static_assert(sizeof(Atomic<std::uint64_t, Counter>) == 8 && alignof(Atomic<std::uint64_t, Counter>) == 8);
static_assert(sizeof(Atomic<std::uint8_t, Counter>) == 1);
static_assert(!std::is_copy_constructible_v<Atomic<std::uint64_t, Counter>>
              && !std::is_move_constructible_v<Atomic<std::uint64_t, Counter>>);

// The seed of a count.  It reads its count when it is built, from an lvalue,
// so it holds no value that the count did not give, and it does not copy and
// does not move.  The swap of relaxed order is a door of the seed, and no
// cell has it.
template <class Count>
concept Seeds = requires(Count&& count) { static_cast<Count&&>(count).load_seed(); };
template <class Cell>
concept SwapsRelaxed =
    requires(Cell& cell) { cell.cas_weak_relaxed(typename Cell::value_type{}, typename Cell::value_type{}); };
using Seed = Atomic<std::uint64_t, Counter>::Seed;
static_assert(std::is_constructible_v<Seed, Atomic<std::uint64_t, Counter>&>
              && !std::is_constructible_v<Seed, Atomic<std::uint64_t, Counter>&&>
              && !std::is_convertible_v<Atomic<std::uint64_t, Counter>&, Seed>);
static_assert(Seeds<Atomic<std::uint64_t, Counter>&> && !Seeds<Atomic<std::uint64_t, Counter>>);
static_assert(!Seeds<Atomic<std::uint64_t, Counter> const&> && !Seeds<Atomic<std::uint64_t>&>);
static_assert(std::is_same_v<decltype(std::declval<Atomic<std::uint64_t, Counter>&>().load_seed()), Seed>);
static_assert(!std::is_default_constructible_v<Seed> && !std::is_copy_constructible_v<Seed>
              && !std::is_move_constructible_v<Seed>);
static_assert(!std::is_constructible_v<Seed, Atomic<std::uint64_t, Counter>&, std::uint64_t>);
static_assert(!std::is_copy_assignable_v<Seed> && !std::is_move_assignable_v<Seed>);
static_assert(!SwapsRelaxed<Atomic<std::uint64_t, Counter>> && !SwapsRelaxed<Atomic<std::uint64_t>>);
static_assert(std::is_same_v<decltype(std::declval<Seed&>().cas_weak_relaxed(1)), bool>);
static_assert(std::is_same_v<decltype(std::declval<Seed const&>().value()), std::uint64_t>);

// The swap of the sequentially consistent order takes each value of the cell
// of each thread, and its failure holds no value.  The cells of one writer and
// the count have no such swap.
template <class Cell>
concept SwapsSeqCst =
    requires(Cell& cell) { cell.cas_seq_cst(typename Cell::value_type{}, typename Cell::value_type{}); };
static_assert(SwapsSeqCst<Atomic<std::int64_t>> && SwapsSeqCst<Atomic<Phase>> && SwapsSeqCst<Atomic<Pair>>);
static_assert(!SwapsSeqCst<Atomic<std::uint64_t, Counter>>);
static_assert(std::is_same_v<decltype(std::declval<Atomic<std::int64_t>&>().cas_seq_cst(0, 1)), Result<Unit, CasLost>>);
static_assert(ErrorValue<CasLost> && std::is_empty_v<CasLost>);

// The claim of a thread.  The cell holds the identity of one word, and it
// does not move.  No door takes an identity, so no thread stores the
// identity of another one, and no door reads the holder with relaxed order.
using ClaimCell = Atomic<ThreadIdentity, ThreadClaim>;
template <class Cell>
concept LoadsRelaxed = requires(Cell const& cell) { cell.load_relaxed(); };
template <class Cell>
concept StoresIdentity = requires(Cell& cell) { cell.store_release(ThreadIdentity::no_thread); };
template <class Cell>
concept ClaimsFor = requires(Cell& cell) { cell.try_claim_by_caller(ThreadIdentity::no_thread); };
static_assert(sizeof(ClaimCell) == sizeof(std::uintptr_t) && alignof(ClaimCell) == alignof(std::uintptr_t));
static_assert(std::is_nothrow_default_constructible_v<ClaimCell>);
static_assert(!std::is_copy_constructible_v<ClaimCell> && !std::is_move_constructible_v<ClaimCell>);
static_assert(!LoadsRelaxed<ClaimCell> && !StoresIdentity<ClaimCell> && !ClaimsFor<ClaimCell>);
static_assert(LoadsAcquire<ClaimCell> && !Swaps<ClaimCell> && !SwapsSeqCst<ClaimCell>);
static_assert(std::is_same_v<decltype(std::declval<ClaimCell const&>().is_held_by_caller()), bool>);
static_assert(std::is_same_v<decltype(std::declval<ClaimCell&>().try_claim_by_caller()), bool>);
static_assert(std::is_same_v<std::underlying_type_t<ThreadIdentity>, std::uintptr_t>);
static_assert(static_cast<std::uintptr_t>(ThreadIdentity::no_thread) == 0);

// The codec of the claim cell works in a constant evaluation, so a constinit
// claim cell needs no dynamic initialization.
[[nodiscard]] consteval bool claim_cell_builds_in_a_constant_evaluation() noexcept {
    ClaimCell const claim{};
    static_cast<void>(claim);
    return true;
}
static_assert(claim_cell_builds_in_a_constant_evaluation());

// The checks of the cell of one writer.  A fresh brand stays in the scope
// that made it, so the aliases of the writers and of the cells are in the
// body of this function.
[[nodiscard]] consteval bool sole_writer_checks() noexcept {
    using HeadWriter = decltype(mint_sole_writer<HeadRole>());
    using TailWriter = decltype(mint_sole_writer<TailRole>());
    using HeadCell = Atomic<std::uint64_t, HeadWriter>;
    using TailPairCell = Atomic<Pair, TailWriter>;

    // Each call site of the mint gives a fresh brand, so two writers of one
    // role are two types.
    static_assert(!std::is_same_v<decltype(mint_sole_writer<HeadRole>()), HeadWriter>);
    static_assert(::foundation::brand::IsBranded<HeadWriter>);

    // A writer is a linear token of one word, its run-time id: it does not
    // copy, and no default constructor, bit copy or key that a caller makes
    // builds one.  A move clears the id of the source, so the move is not
    // trivial, and the end is.
    static_assert(sizeof(HeadWriter) == sizeof(std::uint64_t) && !std::is_empty_v<HeadWriter>);
    static_assert(::foundation::linear::is_linear_v<HeadWriter>);
    static_assert(!std::is_copy_constructible_v<HeadWriter> && !std::is_copy_assignable_v<HeadWriter>);
    static_assert(std::is_nothrow_move_constructible_v<HeadWriter> && std::is_nothrow_move_assignable_v<HeadWriter>);
    static_assert(!std::is_trivially_move_constructible_v<HeadWriter> && std::is_trivially_destructible_v<HeadWriter>);
    static_assert(!std::is_trivially_copyable_v<HeadWriter> && !std::is_default_constructible_v<HeadWriter>);

    // The cell of one writer holds its value and the run-time id of its
    // writer, and it does not move.  Only its writer builds it, so no cell
    // holds an id that no writer has.
    static_assert(sizeof(HeadCell) == 16 && alignof(HeadCell) == 8);
    static_assert(!std::is_copy_constructible_v<HeadCell> && !std::is_move_constructible_v<HeadCell>);
    static_assert(!std::is_convertible_v<HeadCell&, std::uint64_t>);
    static_assert(std::is_constructible_v<HeadCell, HeadWriter const&>
                  && std::is_constructible_v<HeadCell, HeadWriter const&, std::uint64_t>);
    static_assert(!std::is_default_constructible_v<HeadCell> && !std::is_constructible_v<HeadCell, std::uint64_t>);
    static_assert(!std::is_constructible_v<HeadCell, TailWriter const&, std::uint64_t>);

    // The writers and the identities of foundation/core/Identity.h take
    // their run-time ids from one domain of the process, a word each.
    static_assert(std::is_same_v<decltype(detail::take_identity_word()), std::uint64_t>);
    static_assert(noexcept(detail::take_identity_word()));

    // The operations of the writer take its proof, and the cell has no
    // read-modify-write operation.
    static_assert(StoresWith<HeadCell, HeadWriter> && LoadsOwnedWith<HeadCell, HeadWriter> && LoadsAcquire<HeadCell>);
    static_assert(!StoresWith<HeadCell, TailWriter> && !LoadsOwnedWith<HeadCell, TailWriter>);
    static_assert(!StoresWithoutProof<HeadCell> && StoresWithoutProof<Atomic<std::uint64_t>>);
    static_assert(!LoadsOwnedWith<Atomic<std::uint64_t>, HeadWriter>);
    static_assert(!Exchanges<HeadCell> && !Swaps<HeadCell> && !Adds<HeadCell> && !Subtracts<HeadCell>);
    static_assert(!SetsBits<HeadCell> && !Bounds<HeadCell> && Swaps<Atomic<std::uint64_t>>);

    CRUCIBLE_CLOSED_SURFACE(atomic_names, HeadCell);
    CRUCIBLE_CLOSED_SURFACE(atomic_names, TailPairCell);
    CRUCIBLE_CLOSED_SURFACE(atomic_names, HeadWriter);
    return true;
}
static_assert(sole_writer_checks());

// The cell of an owner.  The cell holds its value and nothing else, and it
// does not move.  The write and the read of the owner take the proof of that
// owner and role, and only that proof.  A proof of another owner or of
// another role has no overload, and the cell has no read-modify-write
// operation.  The cell is a cell of its payload, so two threads write it.
class CellOwner;
class OtherCellOwner;
using OwnedHeadCell = Atomic<std::uint64_t, ::foundation::SoleWriterProof<CellOwner, HeadRole>>;
using OwnerProof = ::foundation::SoleWriterProof<CellOwner, HeadRole>;
static_assert(sizeof(OwnedHeadCell) == sizeof(std::uint64_t) && alignof(OwnedHeadCell) == 8);
static_assert(!std::is_copy_constructible_v<OwnedHeadCell> && !std::is_move_constructible_v<OwnedHeadCell>);
static_assert(std::is_default_constructible_v<OwnedHeadCell> && std::is_constructible_v<OwnedHeadCell, std::uint64_t>);
static_assert(StoresWith<OwnedHeadCell, OwnerProof> && LoadsOwnedWith<OwnedHeadCell, OwnerProof>);
static_assert(LoadsAcquire<OwnedHeadCell> && !StoresWithoutProof<OwnedHeadCell>);
static_assert(!StoresWith<OwnedHeadCell, ::foundation::SoleWriterProof<OtherCellOwner, HeadRole>>);
static_assert(!StoresWith<OwnedHeadCell, ::foundation::SoleWriterProof<CellOwner, TailRole>>);
static_assert(!LoadsOwnedWith<OwnedHeadCell, ::foundation::SoleWriterProof<OtherCellOwner, HeadRole>>);
static_assert(!Exchanges<OwnedHeadCell> && !Swaps<OwnedHeadCell> && !Adds<OwnedHeadCell>);
static_assert(::foundation::transfer::Synchronized<OwnedHeadCell> && ::foundation::transfer::Sendable<OwnedHeadCell>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, OwnedHeadCell);

// The cell of one filler.  The cell holds an Option of its value in the word
// of the Option, and it does not move.  Only the proof of the filler fills,
// each thread takes, and the cell has no store, no compare-and-swap and no
// exchange of a value.  A value whose Option is no AtomicValue makes no such
// cell: the general form refuses its writer.
using StashSlot = Atomic<NicheSlot, SoleFiller<CellOwner, HeadRole>>;
template <class Cell, class Proof>
concept FillsWith = requires(Cell& cell, Proof const& proof) {
    { cell.fill(proof, NicheSlot{1}) } -> std::same_as<Option<NicheSlot>>;
};
template <class Cell>
concept Takes = requires(Cell& cell) {
    { cell.take() } -> std::same_as<Option<NicheSlot>>;
};
static_assert(sizeof(StashSlot) == sizeof(std::uint32_t) && alignof(StashSlot) == alignof(std::uint32_t));
static_assert(!std::is_copy_constructible_v<StashSlot> && !std::is_move_constructible_v<StashSlot>);
static_assert(std::is_default_constructible_v<StashSlot> && !std::is_constructible_v<StashSlot, NicheSlot>);
static_assert(FillsWith<StashSlot, OwnerProof> && Takes<StashSlot> && LoadsAcquire<StashSlot>);
static_assert(!FillsWith<StashSlot, ::foundation::SoleWriterProof<OtherCellOwner, HeadRole>>);
static_assert(!FillsWith<StashSlot, ::foundation::SoleWriterProof<CellOwner, TailRole>>);
static_assert(!StoresWithoutProof<StashSlot> && !StoresWith<StashSlot, OwnerProof> && !Exchanges<StashSlot>);
static_assert(!Swaps<StashSlot> && !LoadsOwnedWith<StashSlot, OwnerProof>);
static_assert(::foundation::transfer::Synchronized<StashSlot> && ::foundation::transfer::Sendable<StashSlot>);
static_assert(AtomicCell<StashSlot>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, StashSlot);
CRUCIBLE_CLOSED_SURFACE(atomic_names, SoleFiller<CellOwner, HeadRole>);

// ── The word of a value ───────────────────────────────────────────────

// A seat number that is never zero.  The assignment is user-provided, so the
// seat is not trivially copyable, and its class states the word of its cell
// with the members of the word protocol.  The member niche lets an Option of
// a seat copy.
class Seat {
    std::uint32_t number_ = 1;
    constexpr explicit Seat(std::uint32_t number) noexcept : number_{number} {}

public:
    constexpr Seat(Seat const&) noexcept = default;
    constexpr Seat& operator=(Seat const& other) noexcept {
        number_ = other.number_;
        return *this;
    }
    [[nodiscard]] static constexpr Seat first() noexcept { return Seat{1}; }
    [[nodiscard]] static constexpr Seat niche_empty(niche_key<Seat> const&) noexcept { return Seat{0}; }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<Seat> const&) const noexcept { return number_ == 0; }

    using atomic_word_type = std::uint32_t;
    [[nodiscard]] constexpr atomic_word_type to_atomic_word() const noexcept { return number_; }
    [[nodiscard]] static constexpr Seat from_atomic_word(atomic_word_key<Seat> const&, atomic_word_type word) noexcept {
        return Seat{word};
    }
};

// A seat that derives from Seat, and so names the members of the word
// protocol of its base only.  The protocol reads the own members of a class,
// so the derived seat declares no word, and it has no bits of its own.
class DerivedSeat : public Seat {};

// A seat whose class states that only the empty value of the niche gives the
// empty word, for a niche that states nothing (the word of a stated payload).
class StatedSeat {
    std::uint32_t number_ = 1;
    constexpr explicit StatedSeat(std::uint32_t number) noexcept : number_{number} {}

public:
    constexpr StatedSeat(StatedSeat const&) noexcept = default;
    constexpr StatedSeat& operator=(StatedSeat const& other) noexcept {
        number_ = other.number_;
        return *this;
    }
    [[nodiscard]] static constexpr StatedSeat niche_empty(niche_key<StatedSeat> const&) noexcept {
        return StatedSeat{0};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<StatedSeat> const&) const noexcept { return number_ == 0; }

    using atomic_word_type = std::uint32_t;
    static constexpr niche_statement is_atomic_word_of_niche{};
    [[nodiscard]] constexpr atomic_word_type to_atomic_word() const noexcept { return number_; }
    [[nodiscard]] static constexpr StatedSeat from_atomic_word(atomic_word_key<StatedSeat> const&,
                                                               atomic_word_type word) noexcept {
        return StatedSeat{word};
    }
};

// A seat whose from_atomic_word takes the word alone, beside the keyed one.
class KeylessSeat {
    std::uint32_t number_ = 1;
    constexpr explicit KeylessSeat(std::uint32_t number) noexcept : number_{number} {}

public:
    constexpr KeylessSeat(KeylessSeat const&) noexcept = default;
    constexpr KeylessSeat& operator=(KeylessSeat const& other) noexcept {
        number_ = other.number_;
        return *this;
    }

    using atomic_word_type = std::uint32_t;
    [[nodiscard]] constexpr atomic_word_type to_atomic_word() const noexcept { return number_; }
    [[nodiscard]] static constexpr KeylessSeat from_atomic_word(atomic_word_key<KeylessSeat> const&,
                                                                atomic_word_type word) noexcept {
        return KeylessSeat{word};
    }
    [[nodiscard]] static constexpr KeylessSeat from_atomic_word(atomic_word_type word) noexcept {
        return KeylessSeat{word};
    }
};

// A value with a user-provided assignment, for the protocols that the gate
// refuses.  The tag gives each protocol a type of its own.
template <int Tag>
struct Sealed {
    std::uint32_t number = 1;
    constexpr Sealed() noexcept = default;
    constexpr explicit Sealed(std::uint32_t value) noexcept : number{value} {}
    constexpr Sealed(Sealed const&) noexcept = default;
    constexpr Sealed& operator=(Sealed const& other) noexcept {
        number = other.number;
        return *this;
    }
};

// A value whose destructor is not trivial.
struct Owner {
    std::uint32_t number = 1;
    constexpr Owner() noexcept = default;
    constexpr explicit Owner(std::uint32_t value) noexcept : number{value} {}
    constexpr Owner(Owner const&) noexcept = default;
    constexpr ~Owner() {}
};

// A value with one bit pattern for each value.
struct Bits {
    std::uint32_t number = 1;
};

// A class that holds a word, and is not an integer, an enum or a pointer.
struct WordClass {
    std::uint32_t raw = 0;
};

// The members of a complete protocol with a word of four bytes.
template <class T>
struct FourByteWord {
    using word_type = std::uint32_t;
    static constexpr word_type empty_word = 0;
    [[nodiscard]] static constexpr word_type to_word(T const& value) noexcept { return value.number; }
    [[nodiscard]] static constexpr T from_word(atomic_word_key<T> const&, word_type word) noexcept { return T{word}; }
};

}  // namespace detail::atomic_checks

// The explicit specializations below stand in the check file of the header of
// atomic_word, the home of the reader, so they can give the reader a shape
// that the members of a class do not give.  The rule specialization-home
// refuses each such specialization in a different file.

// from_word takes the key, and a second from_word takes the word alone.
template <>
struct atomic_word<detail::atomic_checks::Sealed<0>>
    : detail::atomic_checks::FourByteWord<detail::atomic_checks::Sealed<0>> {
    using FourByteWord::from_word;
    [[nodiscard]] static constexpr detail::atomic_checks::Sealed<0> from_word(word_type word) noexcept {
        return detail::atomic_checks::Sealed<0>{word};
    }
};

// The word is a class.
template <>
struct atomic_word<detail::atomic_checks::Sealed<1>> {
    using word_type = detail::atomic_checks::WordClass;
    static constexpr word_type empty_word{};
    [[nodiscard]] static constexpr word_type to_word(detail::atomic_checks::Sealed<1> const& value) noexcept {
        return word_type{value.number};
    }
    [[nodiscard]] static constexpr detail::atomic_checks::Sealed<1>
    from_word(atomic_word_key<detail::atomic_checks::Sealed<1>> const&, word_type word) noexcept {
        return detail::atomic_checks::Sealed<1>{word.raw};
    }
};

// to_word can throw.
template <>
struct atomic_word<detail::atomic_checks::Sealed<2>>
    : detail::atomic_checks::FourByteWord<detail::atomic_checks::Sealed<2>> {
    [[nodiscard]] static constexpr word_type to_word(detail::atomic_checks::Sealed<2> const& value) {
        return value.number;
    }
};

// empty_word is not of the word type.
template <>
struct atomic_word<detail::atomic_checks::Sealed<3>>
    : detail::atomic_checks::FourByteWord<detail::atomic_checks::Sealed<3>> {
    static constexpr int empty_word = 0;
};

// empty_word is not a constant.
template <>
struct atomic_word<detail::atomic_checks::Sealed<4>>
    : detail::atomic_checks::FourByteWord<detail::atomic_checks::Sealed<4>> {
    static inline word_type empty_word = 0;
};

// A complete protocol.  An Option of the value takes the word of the value,
// so a protocol of the Option is refused.
template <>
struct atomic_word<detail::atomic_checks::Sealed<5>>
    : detail::atomic_checks::FourByteWord<detail::atomic_checks::Sealed<5>> {};

template <>
struct atomic_word<Option<detail::atomic_checks::Sealed<5>>> {
    using word_type = std::uint32_t;
    static constexpr word_type empty_word = 0;
    [[nodiscard]] static constexpr word_type to_word(Option<detail::atomic_checks::Sealed<5>> const&) noexcept {
        return 1;
    }
    [[nodiscard]] static constexpr Option<detail::atomic_checks::Sealed<5>>
    from_word(atomic_word_key<Option<detail::atomic_checks::Sealed<5>>> const&, word_type) noexcept {
        return Option<detail::atomic_checks::Sealed<5>>{};
    }
};

// from_word takes the key by value, and the key does not copy.
template <>
struct atomic_word<detail::atomic_checks::Sealed<7>>
    : detail::atomic_checks::FourByteWord<detail::atomic_checks::Sealed<7>> {
    [[nodiscard]] static constexpr detail::atomic_checks::Sealed<7>
    from_word(atomic_word_key<detail::atomic_checks::Sealed<7>>, word_type word) noexcept {
        return detail::atomic_checks::Sealed<7>{word};
    }
};

// Complete protocols of a value with a destructor that is not trivial, and
// of a value with bits of its own.
template <>
struct atomic_word<detail::atomic_checks::Owner> : detail::atomic_checks::FourByteWord<detail::atomic_checks::Owner> {};

template <>
struct atomic_word<detail::atomic_checks::Bits> : detail::atomic_checks::FourByteWord<detail::atomic_checks::Bits> {};

namespace detail::atomic_checks {

// A value that keeps an invariant takes the word that it declares, and an
// Option of it takes the same word.
static_assert(!std::is_trivially_copyable_v<Seat>);
static_assert(AtomicWordProtocol<Seat> && AtomicValue<Seat>);
static_assert(AtomicValue<Option<Seat>> && !AtomicWordProtocol<Option<Seat>>);
static_assert(AtomicWordProtocol<Sealed<5>> && AtomicValue<Sealed<5>>);

// Each protocol that is not complete is refused: two doors of from_word, a
// word that is a class, a to_word that can throw, an empty_word of a
// different type, an empty_word that is not a constant, and a from_word that
// takes the key by value.
static_assert(!AtomicValue<Sealed<0>> && !AtomicValue<Sealed<1>> && !AtomicValue<Sealed<2>>);
static_assert(!AtomicValue<Sealed<3>> && !AtomicValue<Sealed<4>> && !AtomicValue<Sealed<7>>);

// A class that states the word of a stated payload for a value whose niche
// states nothing is refused, and a class that states nothing keeps the test
// of the word.
static_assert(word_statement_of(^^StatedSeat) == WordStatement::refused && !AtomicValue<StatedSeat>);
static_assert(word_statement_of(^^Seat) == WordStatement::absent);

// The members of a class give the word of that class only, and a keyless
// from_atomic_word is refused as a keyless from_word is.
static_assert(HasAtomicWord<Seat> && !HasAtomicWord<DerivedSeat> && !AtomicValue<DerivedSeat>);
static_assert(HasAtomicWord<KeylessSeat> && !AtomicValue<KeylessSeat>);
static_assert(atomic_word<Seat>::empty_word == 0);

// A value whose destructor is not trivial, a value with bits of its own, and
// an Option of a value with a word give no word of their own.  A value that
// is not trivially copyable and declares no word has no word at all.
static_assert(!AtomicValue<Owner> && !AtomicValue<Bits> && !AtomicValue<Option<Sealed<5>>>);
static_assert(!AtomicValue<Sealed<6>> && !AtomicValue<Option<Sealed<6>>>);

// An Option of a value whose protocol is not complete is refused too.
static_assert(!AtomicValue<Option<Sealed<0>>> && !AtomicValue<Option<Bits>>);

// Only the codec of a cell makes a key, and the key of one value does not
// open the from_word of a different value.  The key does not copy, and its
// copy is not a bit copy, so no cast makes a key from bytes.
static_assert(!std::is_default_constructible_v<atomic_word_key<Seat>>);
static_assert(!std::is_copy_constructible_v<atomic_word_key<Seat>>
              && !std::is_copy_assignable_v<atomic_word_key<Seat>>);
static_assert(!std::is_trivially_copyable_v<atomic_word_key<Seat>>);
static_assert(!std::is_convertible_v<atomic_word_key<Seat> const&, atomic_word_key<Sealed<5>>>);

// The cell of a value with a word, and of an Option of it, holds the word.
// The error of a compare-and-swap holds the value that the cell held.
static_assert(sizeof(Atomic<Seat>) == 4 && alignof(Atomic<Seat>) == 4);
static_assert(sizeof(Atomic<Option<Seat>>) == 4 && alignof(Atomic<Option<Seat>>) == 4);
static_assert(ErrorValue<CasRefusal<Seat>> && ErrorValue<CasRefusal<Option<Seat>>>);

// The codec works in a constant evaluation, so a constinit cell of a value
// with a word needs no dynamic initialization.
[[nodiscard]] consteval bool word_cell_builds_in_a_constant_evaluation() noexcept {
    Atomic<Seat> const seat_cell{Seat::first()};
    Atomic<Option<Seat>> const empty_cell{};
    Atomic<Option<Seat>> const full_cell{Option<Seat>::some(Seat::first())};
    static_cast<void>(seat_cell);
    static_cast<void>(empty_cell);
    static_cast<void>(full_cell);
    return true;
}
static_assert(word_cell_builds_in_a_constant_evaluation());

CRUCIBLE_CLOSED_SURFACE(atomic_names, Atomic<Seat>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, Atomic<Option<Seat>>);
CRUCIBLE_CLOSED_SURFACE(atomic_names, atomic_word_key<Seat>);

}  // namespace detail::atomic_checks

}  // namespace foundation::core
