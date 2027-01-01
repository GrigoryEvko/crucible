// The compile-time checks of foundation/Closure.h.

#include <foundation/Closure.h>

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Branded.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/StaticText.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>

namespace foundation::closure {

namespace detail::closure_checks {

using ::foundation::core::Atomic;
using ::foundation::core::TextView;
using ::foundation::core::View;

// The policies of the doors of the census: a fork with sibling bodies, the
// job of a stage that the caller waits for, an owned thread, an arm of a
// match, and a walk.
inline constexpr BodyStores asked = BodyStores::AskedByTheDoor;
inline constexpr DoorPolicy fork_policy{Crossing::ConcurrentThreads, QttGrade::One, asked};
inline constexpr DoorPolicy stage_policy{Crossing::SoleThread, QttGrade::One, asked};
inline constexpr DoorPolicy owned_thread_policy{Crossing::Escapes, QttGrade::One, BodyStores::ReachesNoCaller};
inline constexpr DoorPolicy arm_policy{Crossing::SameThread, QttGrade::AtMostOne, asked};
inline constexpr DoorPolicy walk_policy{Crossing::SameThread, QttGrade::Omega, asked};

// Callable classes with one field of each kind.  A class that a source
// writes shows its fields on each compiler.
struct CountsInto {
    int& count;
    void operator()() const noexcept { ++count; }
};
struct AddsToCell {
    Atomic<int>& cell;
    void operator()() const noexcept { static_cast<void>(cell.fetch_add_acq_rel(1)); }
};
struct ReadsLimit {
    int const& limit;
    [[nodiscard]] int operator()() const noexcept { return limit; }
};
struct CellBrand {};
struct ReadsRefInCell {
    Atomic<::foundation::core::Option<::foundation::core::Ref<int const, CellBrand>>> const& cell;
    void operator()() const noexcept {}
};
struct OwnsCount {
    int count = 0;
    [[nodiscard]] int operator()() const noexcept { return count; }
};
struct HoldsView {
    View<int const> values;
    [[nodiscard]] std::size_t operator()() const noexcept { return values.size(); }
};
class[[= ::foundation::linear::linear{}]] Token {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    constexpr Token() noexcept = default;
    constexpr Token(Token&&) noexcept = default;
    constexpr Token& operator=(Token&&) noexcept { return *this; }
    Token(Token const&) = delete("a token has one owner");
    Token& operator=(Token const&) = delete("a token has one owner");
    constexpr ~Token() = default;
};
struct OwnsToken {
    Token token{};
    void operator()() && noexcept {}
};
using BgContext = ::foundation::effects::Ctx<::foundation::effects::Bg, ::foundation::effects::Row<>>;
struct NamesScalar {
    int& scalar;
};
struct HoldsScalarName {
    NamesScalar named;
    void operator()() const noexcept {}
};
struct HoldsContext {
    BgContext const& ctx;
    void operator()() const noexcept {}
};
struct HoldsOnlyABitField {
    unsigned : 8;
    void operator()() const noexcept {}
};

// The facts: the kind and the target of each field.
consteval bool reads_the_facts() {
    const ClosureFacts counts = closure_facts(^^CountsInto);
    const ClosureFacts reads = closure_facts(^^ReadsLimit const&);
    const ClosureFacts owns = closure_facts(^^OwnsCount);
    const CaptureFact count = *counts.begin();
    const CaptureFact limit = *reads.begin();
    const CaptureFact owned = *owns.begin();
    return counts.is_readable() && counts.size() == 1 && count.kind == CaptureKind::BorrowMut
        && (count.target == ^^int)&&limit.kind == CaptureKind::BorrowConst
        && (limit.target == ^^int)&&owned.kind == CaptureKind::OwnValue && (owned.target == ^^int)&&!count.is_context
        && (*closure_facts(^^HoldsContext).begin()).is_context && !closure_facts(^^HoldsOnlyABitField).is_readable();
}
static_assert(reads_the_facts());

// The rules of a door on another thread.
static_assert(check_closure(^^CountsInto, fork_policy, "fork").reason() == Refusal::NotSynchronized);
static_assert(check_closure(^^CountsInto, stage_policy, "stage").is_admitted(),
              "the caller of a stage waits, so the body is the one user of the int");
static_assert(check_closure(^^AddsToCell, fork_policy, "fork").is_admitted());
static_assert(check_closure(^^ReadsLimit, fork_policy, "fork").is_admitted());
static_assert(check_closure(^^OwnsCount, fork_policy, "fork").is_admitted());
static_assert(check_closure(^^OwnsCount, owned_thread_policy, "owned thread").is_admitted());
static_assert(check_closure(^^HoldsView, fork_policy, "fork").is_admitted());

// Rule 8: beside the caller, each borrowed object is Synchronized, also one to
// const, because the caller can write the object while the body reads it.
// A value is SendableBeside, so a value that refers to plain ints refuses.
inline constexpr DoorPolicy beside_policy{Crossing::BesideCaller, QttGrade::One, asked};
static_assert(check_closure(^^ReadsLimit, beside_policy, "beside").reason() == Refusal::NotSynchronized);
static_assert(check_closure(^^CountsInto, beside_policy, "beside").reason() == Refusal::NotSynchronized);
static_assert(check_closure(^^AddsToCell, beside_policy, "beside").is_admitted());
static_assert(check_closure(^^OwnsCount, beside_policy, "beside").is_admitted());
static_assert(check_closure(^^HoldsView, beside_policy, "beside").reason() == Refusal::NotSendableBeside);
static_assert(check_closure(^^HoldsScalarName, beside_policy, "beside").reason() == Refusal::NotSendableBeside);
// The object of a borrow is SynchronizedBeside: a cell of a Ref of a plain int
// gives the body the int that the caller writes.  A fork joins first.
static_assert(check_closure(^^ReadsRefInCell, beside_policy, "beside").reason() == Refusal::NotSynchronizedBeside);
static_assert(check_closure(^^ReadsRefInCell, fork_policy, "fork").is_admitted());
static_assert(check_closure(^^HoldsView, fork_policy, "fork").is_admitted(),
              "a fork joins before the caller runs on, so a view of const ints is Sendable there");
static_assert(check_closure(^^HoldsContext, beside_policy, "beside").reason() == Refusal::CapturedContext);

// Rule 9: a door that lends exclusive runs asks the facts of rule 8, although
// its caller waits.  A borrow of a plain object refuses, by value, by
// reference, by pointer and inside each class that can hold one, also a
// captured closure.  A value with no borrow and a borrow of an Atomic pass.
// The same classes pass a door of concurrent bodies that lends no run.
struct HoldsLimit {
    int limit = 0;
    // A closure that captures the pointer to its const object.
    [[nodiscard]] constexpr auto reads_this() const noexcept {
        return [this] { return limit; };
    }
};
using ReadsThroughThis = decltype(HoldsLimit{}.reads_this());
struct HeldBrand final {};
struct HoldsRef {
    ::foundation::core::Ref<int const, HeldBrand> value;
    [[nodiscard]] int operator()() const noexcept { return *value; }
};
struct HoldsOptionOfView {
    ::foundation::core::Option<View<int const>> values;
    void operator()() const noexcept {}
};
struct HoldsRecordOfView {
    ::foundation::core::Record<int, View<int const>> values;
    void operator()() const noexcept {}
};
struct HoldsArrayOfViews {
    ::foundation::core::FixedArray<View<int const>, 2> values;
    void operator()() const noexcept {}
};
struct HoldsCallable {
    HoldsView read;
    void operator()() const noexcept { static_cast<void>(read()); }
};
struct ReadsCallable {
    HoldsView const& read;
    void operator()() const noexcept { static_cast<void>(read()); }
};
struct ReadsOwner {
    ::foundation::core::FixedArray<int, 2> const& values;
    [[nodiscard]] std::size_t operator()() const noexcept { return values.view().size(); }
};
struct HoldsCellView {
    View<Atomic<int>> cells;
    [[nodiscard]] std::size_t operator()() const noexcept { return cells.size(); }
};
struct OwnsCounts {
    ::foundation::core::FixedArray<int, 2> counts{};
    ::foundation::core::Record<int, float> pair{};
    void operator()() const noexcept {}
};
inline constexpr DoorPolicy loop_policy{Crossing::ConcurrentThreads, QttGrade::Omega, asked, true, true,
                                        RunLoan::Exclusive};
inline constexpr DoorPolicy copies_policy{Crossing::ConcurrentThreads, QttGrade::Omega, asked, true};

template <class Body>
consteval Refusal refusal_at_loop() {
    return check_closure(^^Body, loop_policy, "loop").reason();
}
static_assert(refusal_at_loop<HoldsView>() == Refusal::NotSendableBeside);
static_assert(refusal_at_loop<HoldsScalarName>() == Refusal::NotSendableBeside);
static_assert(refusal_at_loop<HoldsRef>() == Refusal::NotSendableBeside);
static_assert(refusal_at_loop<HoldsOptionOfView>() == Refusal::NotSendableBeside);
static_assert(refusal_at_loop<HoldsRecordOfView>() == Refusal::NotSendableBeside);
static_assert(refusal_at_loop<HoldsArrayOfViews>() == Refusal::NotSendableBeside);
static_assert(refusal_at_loop<HoldsCallable>() == Refusal::NotSendableBeside);
static_assert(refusal_at_loop<ReadsCallable>() == Refusal::NotSynchronized);
static_assert(refusal_at_loop<ReadsLimit>() == Refusal::NotSynchronized);
static_assert(refusal_at_loop<ReadsThroughThis>()
              == (closure_facts(^^ReadsThroughThis).is_readable() ? Refusal::NotSynchronized : Refusal::Unreadable));
static_assert(refusal_at_loop<ReadsOwner>() == Refusal::NotSynchronized);
static_assert(refusal_at_loop<CountsInto>() == Refusal::NotSynchronized);
static_assert(refusal_at_loop<HoldsContext>() == Refusal::CapturedContext);
static_assert(refusal_at_loop<OwnsToken>() == Refusal::LinearGrade);
static_assert(refusal_at_loop<AddsToCell>() == Refusal::None);
static_assert(refusal_at_loop<HoldsCellView>() == Refusal::None);
static_assert(refusal_at_loop<OwnsCount>() == Refusal::None);
static_assert(refusal_at_loop<OwnsCounts>() == Refusal::None);
static_assert(check_closure(^^HoldsView, copies_policy, "copies").is_admitted());
static_assert(check_closure(^^HoldsCallable, copies_policy, "copies").is_admitted());
static_assert(check_closure(^^ReadsCallable, copies_policy, "copies").is_admitted());
static_assert(check_closure(^^ReadsOwner, copies_policy, "copies").is_admitted());
static_assert(check_closure(^^ReadsThroughThis, copies_policy, "copies").is_admitted()
              == closure_facts(^^ReadsThroughThis).is_readable());

// A door that asks no transfer fact, as the raw probe does, still refuses a
// captured context, a borrow that escapes and a linear body that it can call
// more than one time.
inline constexpr DoorPolicy raw_policy{Crossing::ConcurrentThreads, QttGrade::One, asked, false, false};
inline constexpr DoorPolicy raw_escape_policy{Crossing::Escapes, QttGrade::One, BodyStores::ReachesNoCaller, false,
                                              false};
static_assert(check_closure(^^CountsInto, raw_policy, "raw").is_admitted());
static_assert(check_closure(^^HoldsContext, raw_policy, "raw").reason() == Refusal::CapturedContext);
static_assert(check_closure(^^ReadsLimit, raw_escape_policy, "raw").reason() == Refusal::Borrow);
static_assert(check_closure(^^HoldsView, owned_thread_policy, "owned thread").reason() == Refusal::Borrow);
static_assert(check_closure(^^HoldsScalarName, owned_thread_policy, "owned thread").reason() == Refusal::Borrow);

// Rule 4 for a loan of the process: a body that escapes holds the Ref of a const object
// and the Ref of a cell.  The Ref of a word that code can write is refused, because a long
// life does not prove that no thread writes it.  A cell that can hold a borrow of an object
// that ends is refused too, and so is a Ref with a brand that names no life.  A door that
// asks no transfer fact asks the same question.
inline constexpr int process_number = 7;
inline constinit int process_word = 0;
inline constinit Atomic<int> process_cell{};
template <class Loan>
struct HoldsLoan {
    Loan loan;
    void operator()() const noexcept {}
};
struct NoLife {};
template <class Loan>
consteval Refusal refusal_of_loan(DoorPolicy policy) {
    return check_closure(^^HoldsLoan<Loan>, policy, "owned thread").reason();
}
using ::foundation::core::Ref;
using ::foundation::core::ref_of_static;
using ::foundation::core::StaticStorageBrand;
using NumberLoan = decltype(ref_of_static<^^process_number>());
using WordLoan = decltype(ref_of_static<^^process_word>());
using CellLoan = decltype(ref_of_static<^^process_cell>());
using BorrowCellLoan = Ref<Atomic<::foundation::core::Option<Ref<int const, NoLife>>>, StaticStorageBrand>;
static_assert(refusal_of_loan<NumberLoan>(owned_thread_policy) == Refusal::None);
static_assert(refusal_of_loan<NumberLoan const>(owned_thread_policy) == Refusal::None);
static_assert(refusal_of_loan<CellLoan>(owned_thread_policy) == Refusal::None);
static_assert(refusal_of_loan<::foundation::core::Box<CellLoan>>(owned_thread_policy) == Refusal::None);
static_assert(refusal_of_loan<WordLoan>(owned_thread_policy) == Refusal::Borrow);
static_assert(refusal_of_loan<BorrowCellLoan>(owned_thread_policy) == Refusal::Borrow);
static_assert(refusal_of_loan<Ref<int const, NoLife>>(owned_thread_policy) == Refusal::Borrow);
static_assert(refusal_of_loan<Ref<Atomic<int>, NoLife>>(owned_thread_policy) == Refusal::Borrow);
static_assert(refusal_of_loan<Atomic<int>&>(owned_thread_policy) == Refusal::Borrow);
static_assert(refusal_of_loan<NumberLoan>(raw_escape_policy) == Refusal::None
              && refusal_of_loan<WordLoan>(raw_escape_policy) == Refusal::Borrow);

// Rule 11: at a door that refuses the stores of a body, no field can keep a
// borrow of the frame of the body.  A cell of a Ref is Synchronized, so the
// transfer rules admit it, and a raw door asks no transfer rule at all.  A cell
// of an int, a cell behind a const reference and a View by value take no such
// borrow.  The rule also holds on the calling thread.
struct KeptBrand {};
using CellOfRef = Atomic<::foundation::core::Option<::foundation::core::Ref<int const, KeptBrand>>>;
struct KeepsInCell {
    CellOfRef& cell;
    void operator()() const noexcept {}
};
struct ReadsCell {
    CellOfRef const& cell;
    void operator()() const noexcept {}
};
inline constexpr DoorPolicy closed_policy{Crossing::ConcurrentThreads, QttGrade::One, BodyStores::Refused};
inline constexpr DoorPolicy closed_raw_policy{Crossing::ConcurrentThreads, QttGrade::One, BodyStores::Refused, false,
                                              false};
inline constexpr DoorPolicy closed_here_policy{Crossing::SameThread, QttGrade::One, BodyStores::Refused};
static_assert(check_closure(^^KeepsInCell, fork_policy, "fork").is_admitted());
static_assert(check_closure(^^KeepsInCell, closed_policy, "closed").reason() == Refusal::KeepsBorrow);
static_assert(check_closure(^^KeepsInCell, closed_raw_policy, "closed raw").reason() == Refusal::KeepsBorrow);
static_assert(check_closure(^^KeepsInCell, closed_here_policy, "closed here").reason() == Refusal::KeepsBorrow);
static_assert(check_closure(^^ReadsCell, closed_policy, "closed").is_admitted());
static_assert(check_closure(^^AddsToCell, closed_policy, "closed").is_admitted());
static_assert(check_closure(^^HoldsView, closed_policy, "closed").is_admitted());
static_assert(check_closure(^^CountsInto, closed_policy, "closed").reason() == Refusal::NotSynchronized);

// The caller keeps a body that the door takes by a reference.  So a View of its
// own is a slot of the caller there, and through a const reference only a mutable
// one.  A specialization of a class template is such a body too.
struct RemembersView {
    mutable View<int const> kept;
    void operator()() const noexcept {}
};
template <class Element>
struct HoldsViewOf {
    View<Element const> kept;
    void operator()() const noexcept {}
};
static_assert(check_closure(^^HoldsView&, closed_here_policy, "closed here").reason() == Refusal::KeepsBorrow);
static_assert(check_closure(^^HoldsViewOf<int>&, closed_here_policy, "closed here").reason() == Refusal::KeepsBorrow);
static_assert(check_closure(^^RemembersView const&, closed_here_policy, "closed here").reason()
              == Refusal::KeepsBorrow);
static_assert(check_closure(^^HoldsView const&, closed_here_policy, "closed here").is_admitted());
static_assert(check_closure(^^HoldsView, closed_here_policy, "closed here").is_admitted());

// Rule 12: at such a door neither the body nor a field of it is a CallRef.  A door
// that asks the store gate itself has the question holds_erased_call.
using Erased = ::foundation::core::CallRef<void() noexcept>;
struct CapturesErased {
    Erased const& call;
    void operator()() const noexcept { call(); }
};
static_assert(check_closure(^^Erased const&, closed_here_policy, "closed here").reason() == Refusal::ErasedCall);
static_assert(check_closure(^^CapturesErased, closed_here_policy, "closed here").reason() == Refusal::ErasedCall);
static_assert(check_closure(^^CapturesErased, walk_policy, "walk").is_admitted());
static_assert(holds_erased_call(^^Erased&) && holds_erased_call(^^CapturesErased) && !holds_erased_call(^^HoldsView));

// Rule 13: at a door that refuses a wait, no field gives the body a write of an object that
// two threads can write.  The route does not matter: a borrow, a pointer, a member at a
// depth, an owner on the heap, a View, or a class that hides what it reaches.  A borrow
// that only reads passes.
inline constexpr DoorPolicy in_turn_policy{
    .crossing = Crossing::SameThread, .calls = QttGrade::One, .stores = asked, .waits = SiblingWaits::Refused};
template <class Body>
consteval Refusal refusal_in_turn() {
    return check_closure(^^Body, in_turn_policy, "in turn").reason();
}
struct ReadsOneCell {
    Atomic<int> const& cell;
    void operator()() const noexcept {}
};
struct PartWithACell {
    int before = 0;
    ::foundation::core::FixedArray<Atomic<int>, 2> cells{};
};
struct ReadsPartWithACell {
    PartWithACell const& part;
    void operator()() const noexcept {}
};
struct OwnsCellOnTheHeap {
    ::foundation::core::Box<Atomic<int>> cell;
    void operator()() const noexcept {}
};
struct HoldsOptionOfCellRef {
    ::foundation::core::Option<::foundation::core::Ref<Atomic<int>, HeldBrand>> cell;
    void operator()() const noexcept {}
};
struct[[= ::foundation::transfer::synchronized{}]] StatesTwoWriters {};
struct WritesTheStatedClass {
    StatesTwoWriters& object;
    void operator()() const noexcept {}
};
struct OnlyDeclared;
struct ReadsTheDeclaredClass {
    OnlyDeclared const& object;
    void operator()() const noexcept {}
};
static_assert(refusal_in_turn<AddsToCell>() == Refusal::SharedCell);
static_assert(refusal_in_turn<ReadsOneCell>() == Refusal::None);
static_assert(::foundation::transfer::first_shared_cell(^^Atomic<int>*, ::foundation::transfer::NondetTag::Absent)
              == ^^Atomic<int>);
static_assert(refusal_in_turn<ReadsPartWithACell>() == Refusal::None);
static_assert(refusal_in_turn<OwnsCellOnTheHeap>() == Refusal::SharedCell);
static_assert(refusal_in_turn<HoldsOptionOfCellRef>() == Refusal::SharedCell);
static_assert(refusal_in_turn<HoldsCellView>() == Refusal::SharedCell);
static_assert(refusal_in_turn<WritesTheStatedClass>() == Refusal::SharedCell);
static_assert(refusal_in_turn<ReadsTheDeclaredClass>() == Refusal::SharedCell);
static_assert(refusal_in_turn<CapturesErased>() == Refusal::SharedCell);
static_assert(refusal_in_turn<HoldsOnlyABitField>() == Refusal::Unreadable);
static_assert(check_closure(^^AddsToCell, walk_policy, "walk").is_admitted());

// A class that states lends_no_wait{} passes rule 13, also behind a second class, for a
// body with no tag of Nondet.  A body gets the tag from a capture or from the door.
struct[[= ::foundation::transfer::synchronized{}]][[= ::foundation::transfer::lends_no_wait{}]] LendsNoWait {
    ::foundation::effects::cap::Nondet own_tag;
};
struct AddsProgress {
    LendsNoWait const& progress;
    void operator()() const noexcept {}
};
struct BorrowsTheHolder {
    AddsProgress const& holder;
    void operator()() const noexcept {}
};
struct ReadsProgress {
    LendsNoWait const& progress;
    ::foundation::effects::cap::Nondet nondet;
    void operator()() const noexcept {}
};
struct AddsToBoth {
    LendsNoWait const& progress;
    Atomic<int>& cell;
    void operator()() const noexcept {}
};
// The tag comes from a context inside the class of a second capture, by value and by a
// borrow.
struct KeepsAContext {
    int before = 0;
    ::foundation::effects::Ctx<::foundation::effects::Bg,
                               ::foundation::effects::Row<::foundation::effects::Effect::Nondet>>
        ctx;
};
template <class Holder>
struct ReadsThroughAHolder {
    LendsNoWait const& progress;
    Holder holder;
    void operator()() const noexcept {}
};
inline constexpr DoorPolicy in_turn_with_nondet_policy{.crossing = Crossing::SameThread,
                                                       .calls = QttGrade::One,
                                                       .stores = asked,
                                                       .waits = SiblingWaits::RefusedWithNondet};
static_assert(refusal_in_turn<AddsProgress>() == Refusal::None);
static_assert(refusal_in_turn<BorrowsTheHolder>() == Refusal::None);
static_assert(refusal_in_turn<ReadsProgress>() == Refusal::SharedCell);
static_assert(refusal_in_turn<AddsToBoth>() == Refusal::SharedCell);
static_assert(refusal_in_turn<ReadsThroughAHolder<KeepsAContext>>() == Refusal::SharedCell);
static_assert(refusal_in_turn<ReadsThroughAHolder<KeepsAContext const&>>() == Refusal::SharedCell);
static_assert(refusal_in_turn<ReadsThroughAHolder<PartWithACell>>() == Refusal::SharedCell);
static_assert(refusal_in_turn<ReadsThroughAHolder<int>>() == Refusal::None);
static_assert(check_closure(^^AddsProgress, in_turn_with_nondet_policy, "in turn").reason() == Refusal::SharedCell);

// Rule 14: each body reads an element of an input as const, so only a cell that it can
// write there counts.  A cell inside an element that one body writes is its own.  A borrow
// that is not const leads each of them to one cell.
struct BorrowsACell {
    ::foundation::core::Ref<Atomic<int>, HeldBrand> const cell;
};
struct CountsItsReads {
    mutable Atomic<int> reads{0};
};
template <class Element, class Body = AddsProgress>
consteval bool passes(LentTo bodies, SiblingWaits waits = SiblingWaits::Refused) {
    return check_lent_element(^^Element, bodies, ^^Body, waits, "loop").is_admitted();
}
static_assert(passes<float const>(LentTo::EachBody) && passes<View<int const>>(LentTo::EachBody));
static_assert(passes<PartWithACell>(LentTo::EachBody) && passes<PartWithACell>(LentTo::OneBody));
static_assert(!passes<CountsItsReads>(LentTo::EachBody) && passes<CountsItsReads>(LentTo::OneBody));
static_assert(!passes<BorrowsACell>(LentTo::EachBody) && !passes<BorrowsACell>(LentTo::OneBody));
static_assert(passes<View<int const>>(LentTo::OneBody) && passes<Atomic<int>>(LentTo::OneBody));
static_assert(passes<AddsProgress>(LentTo::EachBody) && !passes<AddsProgress, ReadsProgress>(LentTo::EachBody));
static_assert(!passes<ReadsProgress>(LentTo::EachBody));
static_assert(!passes<AddsProgress>(LentTo::OneBody, SiblingWaits::RefusedWithNondet));
static_assert(passes<PartWithACell>(LentTo::EachBody, SiblingWaits::Open));

// An element that one body writes can hold a cell of its own beside a borrow that leads to
// no cell.  The rule asks where each borrow leads: a member, a reference, a pointer, an
// element of an owner, and a borrow behind a borrow.
struct OwnCellAndARun {
    Atomic<int> own{0};
    View<int const> run;
};
struct NamesACellByReference {
    Atomic<int>& cell;
};
struct KeepsTheBorrowInside {
    View<int const> run;
    BorrowsACell inner;
};
static_assert(passes<OwnCellAndARun>(LentTo::OneBody) && passes<OwnCellAndARun>(LentTo::EachBody));
static_assert(passes<::foundation::core::HeapArray<Atomic<int>>>(LentTo::OneBody));
static_assert(!passes<::foundation::core::HeapArray<Atomic<int>>>(LentTo::EachBody));
static_assert(!passes<NamesACellByReference>(LentTo::OneBody) && !passes<Atomic<int>*>(LentTo::OneBody));
static_assert(!passes<KeepsTheBorrowInside>(LentTo::OneBody));
static_assert(!passes<View<BorrowsACell const>>(LentTo::OneBody) && !passes<Atomic<int>* [2]>(LentTo::OneBody));
// A const name of a cell passes alone.  Beside written elements that hold a cell, it can
// name the cell of a sibling, so the pair does not pass.
struct NamesACellAsConst {
    ::foundation::core::Ref<Atomic<int> const, HeldBrand> const cell;
};
template <class Written, class Reader>
consteval bool passes_beside(LentTo bodies, SiblingWaits waits = SiblingWaits::Refused) {
    return check_written_element(^^Written, ^^Reader, bodies, ^^AddsProgress, waits, "loop").is_admitted();
}
static_assert(passes<NamesACellAsConst>(LentTo::OneBody) && passes<NamesACellAsConst>(LentTo::EachBody));
static_assert(passes_beside<int, ReadsOneCell>(LentTo::EachBody) && passes_beside<int, PartWithACell>(LentTo::OneBody));
static_assert(!passes_beside<PartWithACell, ReadsOneCell>(LentTo::EachBody));
static_assert(passes_beside<PartWithACell, AddsProgress>(LentTo::EachBody));
static_assert(!passes_beside<PartWithACell, NamesACellAsConst>(LentTo::OneBody));
static_assert(passes_beside<PartWithACell, PartWithACell>(LentTo::OneBody));
static_assert(passes_beside<PartWithACell, ReadsOneCell>(LentTo::EachBody, SiblingWaits::Open));
// An owner leads where its elements lead, and its own pointer leads nowhere.
using ::foundation::core::Box;
using ::foundation::core::HeapArray;
static_assert(passes<HeapArray<OwnCellAndARun>>(LentTo::OneBody) && passes<Box<OwnCellAndARun>>(LentTo::OneBody));
static_assert(!passes<HeapArray<BorrowsACell>>(LentTo::OneBody) && !passes<Box<BorrowsACell>>(LentTo::OneBody));
// An erased borrow names no target, so it can lead to a cell.
struct HidesWhatItCalls {
    ::foundation::core::ErasedCall const call;
};
static_assert(!passes<HidesWhatItCalls>(LentTo::OneBody) && passes<::foundation::core::StaticText>(LentTo::OneBody));
// A borrow can name its target by the bytes of the target, so only its statement shows it.
template <class Target>
struct[[= ::foundation::transfer::refers{^^Target}]] NamesItByItsBytes {
    View<unsigned char const> bytes;
};
static_assert(!passes<NamesItByItsBytes<Atomic<int>>>(LentTo::OneBody));
static_assert(passes<NamesItByItsBytes<int const>>(LentTo::OneBody));
// A slot keeps its value in plain bytes, so only its type argument shows the borrow.
template <class Value>
using Slot = ::foundation::core::HandoffSlot<Value, HeldBrand, KeepsTheBorrowInside>;
static_assert(!passes<Slot<BorrowsACell>>(LentTo::OneBody) && passes<Slot<View<int const>>>(LentTo::OneBody));
static_assert(passes<BorrowsACell>(LentTo::OneBody, SiblingWaits::Open));

// A body that shares only objects that nobody writes, and a body that owns its state,
// have nothing to wait on.
struct OwnsItsBox {
    ::foundation::core::Box<int> value;
    void operator()() const noexcept {}
};
struct WritesItsOwnRun {
    ::foundation::core::ViewMut<int, HeldBrand> run;
    void operator()() const noexcept {}
};
static_assert(refusal_in_turn<ReadsLimit>() == Refusal::None && refusal_in_turn<HoldsView>() == Refusal::None);
static_assert(refusal_in_turn<OwnsCount>() == Refusal::None && refusal_in_turn<OwnsCounts>() == Refusal::None);
static_assert(refusal_in_turn<OwnsItsBox>() == Refusal::None && refusal_in_turn<WritesItsOwnRun>() == Refusal::None);
static_assert(refusal_in_turn<HoldsRef>() == Refusal::None && refusal_in_turn<HoldsOptionOfView>() == Refusal::None);

// The escape rule reads an owner of the base by its type arguments
// (holds_borrow_ of foundation/core/Choice.h).  A body that owns a Box of an
// int by value owns the object of the Box, so it escapes.  A body that owns a
// Box of a View holds a borrow, and the rule refuses it.
struct OwnsBox {
    ::foundation::core::Box<int> held;
    void operator()() && noexcept {}
};
struct OwnsBoxOfView {
    ::foundation::core::Box<View<int const>> held;
    void operator()() && noexcept {}
};
static_assert(check_closure(^^OwnsBox, owned_thread_policy, "owned thread").is_admitted());
static_assert(check_closure(^^OwnsBoxOfView, owned_thread_policy, "owned thread").reason() == Refusal::Borrow);

// The escape rule refuses a value that holds a scope brand, also when it holds no
// borrow.  A door that joins its body in the frame takes the value.  A brand of a
// named owner is no scope brand, so its index escapes.
template <class Brand>
struct HoldsIndex {
    ::foundation::core::BrandedIndex<Brand> held;
    void operator()() const noexcept {}
};
struct OwnerBrand final {};
consteval bool refuses_an_index_of_a_call_at_an_escaping_door() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    return check_closure(^^HoldsIndex<Scope>, owned_thread_policy, "owned thread").reason() == Refusal::ScopeBrand
        && check_closure(^^HoldsIndex<Scope>, raw_escape_policy, "raw").reason() == Refusal::ScopeBrand
        && check_closure(^^HoldsIndex<Scope>, stage_policy, "stage").is_admitted()
        && check_closure(^^HoldsIndex<Scope>, fork_policy, "fork").is_admitted()
        && check_closure(^^HoldsIndex<OwnerBrand>, owned_thread_policy, "owned thread").is_admitted();
}
static_assert(refuses_an_index_of_a_call_at_an_escaping_door());

static_assert(check_closure(^^HoldsScalarName, stage_policy, "stage").reason() == Refusal::NotSendable);
static_assert(check_closure(^^HoldsScalarName, fork_policy, "fork").reason() == Refusal::NotSendable);
static_assert(check_closure(^^ReadsLimit, owned_thread_policy, "owned thread").reason() == Refusal::Borrow);
static_assert(check_closure(^^HoldsContext, stage_policy, "stage").reason() == Refusal::CapturedContext);
static_assert(check_closure(^^HoldsOnlyABitField, stage_policy, "stage").reason() == Refusal::Unreadable);

// The rules of a door on the calling thread: only the call grade.
static_assert(check_closure(^^CountsInto, arm_policy, "arm").is_admitted());
static_assert(check_closure(^^HoldsContext, walk_policy, "walk").is_admitted());
static_assert(check_closure(^^HoldsOnlyABitField, walk_policy, "walk").is_admitted());
static_assert(check_closure(^^OwnsToken, stage_policy, "stage").is_admitted());
static_assert(check_closure(^^OwnsToken, arm_policy, "arm").reason() == Refusal::LinearGrade);
static_assert(check_closure(^^OwnsToken, walk_policy, "walk").reason() == Refusal::LinearGrade);

// A lambda.  A lambda with no capture holds no field, and each door admits
// it.  A lambda with a capture of an int by copy is admitted at a stage
// exactly when the compiler shows its field, and refused as unreadable when
// it does not, so the pin holds on each compiler.
inline constexpr auto captures_nothing = [] { return 1; };
inline constexpr auto copies_a_seed = [seed = 3] { return seed; };
static_assert(check_closure(^^decltype(captures_nothing), fork_policy, "fork").is_admitted());
static_assert(check_closure(^^decltype(copies_a_seed), stage_policy, "stage").reason()
              == (closure_facts(^^decltype(copies_a_seed)).is_readable() ? Refusal::None : Refusal::Unreadable));
// The next call of a lambda that the caller keeps reads what this call left in a
// capture, so rule 11 reads such a lambda as it reads a named class.
inline constexpr auto holds_a_view = [kept = View<int const>{}] { return kept.size(); };
using KeptLambda = std::remove_const_t<decltype(holds_a_view)>;
static_assert(check_closure(^^KeptLambda&, closed_here_policy, "closed here").reason() == Refusal::KeepsBorrow);
static_assert(check_closure(^^KeptLambda const&, closed_here_policy, "closed here").is_admitted());
static_assert(check_closure(^^KeptLambda, closed_here_policy, "closed here").is_admitted());

// The message names the door, the field, its type, the cause and the first
// part that refuses.
consteval bool starts_with(ClosureVerdict const& verdict, TextView expected) {
    std::size_t index = 0;
    for (char const letter : expected) {
        if (index >= verdict.size() || verdict.data()[index] != letter) return false;
        ++index;
    }
    return true;
}
consteval bool holds_text(ClosureVerdict const& verdict, TextView expected) {
    std::size_t size = 0;
    for (char const letter : expected) {
        static_cast<void>(letter);
        ++size;
    }
    for (std::size_t start = 0; start + size <= verdict.size(); ++start) {
        std::size_t index = 0;
        bool is_match = true;
        for (char const letter : expected) {
            if (verdict.data()[start + index] != letter) {
                is_match = false;
                break;
            }
            ++index;
        }
        if (is_match) return true;
    }
    return false;
}
static_assert(starts_with(check_closure(^^CountsInto, fork_policy, "fork"),
                          "fork: the body captures `count` (field count, type int&).  The bodies or copies"));
static_assert(holds_text(check_closure(^^CountsInto, fork_policy, "fork"), "The first part that refuses it: int"));
static_assert(holds_text(check_closure(^^HoldsView, owned_thread_policy, "owned thread"), "a borrow dangles"));
static_assert(starts_with(check_closure(^^OwnsToken, arm_policy, "arm"), "arm: the body owns a linear value"));
static_assert(holds_text(check_closure(^^OwnsToken, arm_policy, "arm"), "This door can skip the call"));
static_assert(check_closure(^^AddsToCell, fork_policy, "fork").size() == 0, "a pass builds no message");

// The message of a door that lends exclusive runs names the capture and the
// door of the inputs.
static_assert(starts_with(check_closure(^^HoldsView, loop_policy, "loop"),
                          "loop: the body captures `values` (field values, type "));
static_assert(holds_text(check_closure(^^HoldsView, loop_policy, "loop"),
                         "The value can refer to a run that a second body of this door writes"));
static_assert(holds_text(check_closure(^^HoldsView, loop_policy, "loop"), "Give the run to the door in reads()"));
static_assert(starts_with(check_closure(^^ReadsLimit, loop_policy, "loop"),
                          "loop: the body captures `limit` (field limit, type const int&).  The object of this borrow "
                          "can lie in a run that a second body of this door writes"));
static_assert(holds_text(check_closure(^^ReadsLimit, loop_policy, "loop"), "Give the run to the door in reads()"));
static_assert(holds_text(check_closure(^^ReadsCallable, loop_policy, "loop"), "The first part that refuses it: "));

// A door that refuses a wait names the place of a result: the part that it lends, a region
// of the results when its elements are const, or the value of the body when it lends no run.
// The text of a race there tells that an Atomic is no cure.
inline constexpr DoorPolicy independent_loop_policy{.crossing = Crossing::ConcurrentThreads,
                                                    .calls = QttGrade::Omega,
                                                    .stores = asked,
                                                    .lends_runs = RunLoan::Exclusive,
                                                    .waits = SiblingWaits::Refused};
inline constexpr DoorPolicy independent_reads_policy{.crossing = Crossing::ConcurrentThreads,
                                                     .calls = QttGrade::Omega,
                                                     .stores = asked,
                                                     .lends_runs = RunLoan::ReadOnly,
                                                     .waits = SiblingWaits::Refused};
inline constexpr DoorPolicy independent_map_policy{
    .crossing = Crossing::ConcurrentThreads, .calls = QttGrade::Omega, .stores = asked, .waits = SiblingWaits::Refused};
static_assert(holds_text(check_closure(^^AddsToCell, independent_loop_policy, "loop"),
                         "write it into the part that the loop lends the body"));
static_assert(holds_text(check_closure(^^AddsToCell, independent_reads_policy, "loop"),
                         "open the loop over a region of the results and give the run to it in reads()"));
static_assert(holds_text(check_closure(^^AddsToCell, independent_map_policy, "reduce"),
                         "Give a count or a sum back as the value of the body.  Count progress"));
static_assert(holds_text(check_closure(^^ReadsLimit, independent_loop_policy, "loop"),
                         "This door runs independent bodies, so it takes no Atomic and no channel"));
static_assert(!holds_text(check_closure(^^ReadsLimit, loop_policy, "loop"), "This door runs independent bodies"));

// The text of a type of about 900 letters nearly fills the message.  It ends with three
// dots, so the cause, the fix and the part that refuses stay in the message.  GCC also writes
// the extent of a View when an earlier use in the unit names it, and the text then has about
// 1200 letters.
template <class First, class Second>
struct TwoNames final {
    First first;
};
using TwoViews = TwoNames<View<int const>, View<int const>>;
using EightViews = TwoNames<TwoNames<TwoViews, TwoViews>, TwoNames<TwoViews, TwoViews>>;
struct HoldsALongType {
    TwoNames<EightViews, TwoNames<TwoViews, View<int const>>> values;
    void operator()() const noexcept;
};
consteval std::size_t count_letters_of_the_long_type() {
    return ::foundation::reflect::detail::static_name_chars_<^^HoldsALongType>(
               std::meta::display_string_of(std::meta::type_of(^^HoldsALongType::values)))
        .size;
}
static_assert(count_letters_of_the_long_type() > 850 && count_letters_of_the_long_type() < 1250);
static_assert(holds_text(check_closure(^^HoldsALongType, loop_policy, "loop"),
                         "...).  The value can refer to a run that a second body of this door writes"));
static_assert(holds_text(check_closure(^^HoldsALongType, loop_policy, "loop"), "Give the run to the door in reads()"));
static_assert(holds_text(check_closure(^^HoldsALongType, loop_policy, "loop"), "The first part that refuses it: "));

}  // namespace detail::closure_checks

}  // namespace foundation::closure
