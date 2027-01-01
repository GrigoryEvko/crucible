// The compile-time checks of foundation/Transfer.h.

#include <foundation/Transfer.h>

#include <foundation/ChannelBinding.h>
#include <foundation/Sharded.h>
#include <foundation/SlotCell.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/core/ArenaFrame.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Id.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/RingCells.h>
#include <foundation/core/RunSet.h>
#include <foundation/core/StaticText.h>
#include <foundation/core/Strided.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

namespace foundation::transfer {

namespace detail::transfer_self_test {

// Rule 2 and rule 3: a scalar and a pointer to a function hold each property,
// and a pointer to an object holds none.
static_assert(Sendable<int> && Shareable<int> && Sendable<double> && Sendable<void (*)()>);
static_assert(!Sendable<int*> && !Shareable<int*> && !Sendable<int const*>);

// Rule 1: a reference to const asks Shareable of its target.  A reference to a
// target that is not const asks that two threads can write the target.
struct ConstRef {
    int const& value;
};
struct PlainRef {
    int& value;
};
struct AtomicRef {
    ::foundation::core::Atomic<int>& value;
};
static_assert(Sendable<ConstRef> && !Sendable<PlainRef> && Sendable<AtomicRef>);

// Rule 4: an array holds a property when its element holds it.
static_assert(Sendable<int[4]> && !Sendable<int* [2]>);

// Rule 5: a statement wins over the fields.  The field of StatedSend refers to
// a plain int, which alone refuses each property.
struct[[= sendable{}]] StatedSend {
    int& value;
};
struct[[= not_sendable{}]] RefusedSend {
    int value = 0;
};
static_assert(Sendable<StatedSend> && !Shareable<StatedSend> && !Sendable<RefusedSend> && Shareable<RefusedSend>);

// The check of a statement of sendable{} reads the parts and the type
// arguments that a mark names as objects.  A log whose doors take the proof of
// its owner thread by reference holds no proof, so a statement of sendable{}
// over a bound proof argument stands, as for the transaction log of a Vigil.
// The negative fixtures neg_transfer_sendable_over_a_bound_member and
// neg_transfer_sendable_over_a_bound_pointer hold a bound member and a pointer
// to one.
struct[[= thread_bound{}]] OwnerThreadProof {
    int stage = 0;
};
template <class Owner>
class[[= sendable{}]] ProofGatedLog {
public:
    [[nodiscard]] int size(Owner const& /*owner*/) const noexcept { return count_; }

private:
    int count_ = 0;
};
static_assert(Sendable<ProofGatedLog<OwnerThreadProof>> && !Sendable<OwnerThreadProof>);

// Rule 6: a class of the base that states by_arguments holds a property when
// each type argument that it owns holds it, and its member is not read: the
// member refers to a plain int, which alone refuses each property.
// by_arguments{} owns each type argument, so a second argument that is not
// Sendable refuses the class.  by_arguments<0>{} owns only the first one, and
// the walk asks nothing of the other arguments, also of one that is only
// declared.
template <class T>
struct[[= by_arguments{}]] Owner {
    int& unread;
};
template <class T, class Other>
struct[[= by_arguments{}]] OwnerOfTwo {
    int& unread;
};
template <class T, class Authority>
struct[[= by_arguments<0>{}]] OwnerOfAuthority {
    int& unread;
};
template <class Authority, class T>
struct[[= by_arguments<1>{}]] OwnerOfSecond {
    int& unread;
};
struct DeclaredAuthority;
static_assert(Sendable<Owner<int>> && !Sendable<Owner<int*>>);
static_assert(Sendable<OwnerOfTwo<int, long>> && !Sendable<OwnerOfTwo<int, int*>> && !Sendable<OwnerOfTwo<int*, int>>);
static_assert(Sendable<OwnerOfAuthority<int, int*>> && Sendable<OwnerOfAuthority<int, DeclaredAuthority>>);
static_assert(!Sendable<OwnerOfAuthority<int*, int>>);
static_assert(Sendable<OwnerOfSecond<int*, int>> && !Sendable<OwnerOfSecond<int, int*>>);
static_assert(Sendable<::foundation::core::Box<int>>);
static_assert(Sendable<::foundation::core::BoxWord<int, DeclaredAuthority>>);

// Rule 1 for a class that states refers: a Ref of a target that two threads
// can write is Sendable, and a Ref of a plain int is not.
consteval bool are_refs_checked() {
    ::foundation::core::Atomic<int> cell{0};
    int plain = 0;
    return holds(^^decltype(::foundation::core::to(cell)), Property::Send)
        && !holds(^^decltype(::foundation::core::to(plain)), Property::Send);
}
static_assert(are_refs_checked());

// Rule 1 for a class that states refers_unique: a ViewMut and a StridedViewMut
// are Sendable when their element is Sendable.  They are Shareable only when
// two threads can write their element, because a const one can still write
// the run.  Two threads never write one of them at the same time.
struct ViewBrand {};
using IntRun = ::foundation::core::ViewMut<int, ViewBrand>;
using IntRows = ::foundation::core::StridedViewMut<int, 2, ViewBrand>;
using PointerRun = ::foundation::core::ViewMut<int*, ViewBrand>;
static_assert(Sendable<IntRun> && !Shareable<IntRun> && !Synchronized<IntRun>);
static_assert(Sendable<IntRows> && !Shareable<IntRows> && !Synchronized<IntRows>);
static_assert(!Sendable<PointerRun> && !Shareable<PointerRun>);
static_assert(!Sendable<IntRun const&> && !Sendable<IntRun&>);
static_assert(first_refusal(^^IntRun, Property::Share) == std::meta::dealias(^^IntRun));
static_assert(first_refusal(^^PointerRun, Property::Send) == ^^int*);

// Rule 1 for each run of a RunSet: the first element of a run states
// refers{}.  A copy of a set refers to the same runs, and the set keeps the
// address that set<I> took, so a set of runs of plain ints holds no property,
// also when the set gives only const elements.  A set of runs of const
// elements gives only const elements, also through a copy, so it holds each
// property when two threads can read each element.
struct HoldsBorrow {
    int& target;
};
using WritableRuns =
    ::foundation::core::RunSet<unsigned short, ::foundation::core::RunOf<int, 0>, ::foundation::core::RunOf<double, 1>>;
using ReadRuns = ::foundation::core::RunSet<unsigned short, ::foundation::core::RunOf<int const, 0>,
                                            ::foundation::core::RunOf<double const, 1>>;
using AddressRuns = ::foundation::core::RunSet<unsigned short, ::foundation::core::RunOf<HoldsBorrow const, 0>>;
using CellRuns =
    ::foundation::core::RunSet<unsigned short, ::foundation::core::RunOf<::foundation::core::Atomic<int>, 0>>;
static_assert(!Shareable<WritableRuns> && !Sendable<WritableRuns> && !SendableBeside<WritableRuns>);
static_assert(Shareable<ReadRuns> && Sendable<ReadRuns> && !SendableBeside<ReadRuns>);
static_assert(Shareable<CellRuns> && Sendable<CellRuns> && SendableBeside<CellRuns>);
static_assert(!Shareable<AddressRuns> && first_refusal(^^AddressRuns, Property::Share) == ^^HoldsBorrow);
static_assert(!Synchronized<ReadRuns>, "two threads cannot write the counts of one set");
// A set of runs of an arena holds the same properties.
struct RunsArena {};
using ArenaWritableRuns = ::foundation::core::ArenaRunSet<unsigned short, RunsArena, ::foundation::core::RunOf<int, 0>>;
using ArenaReadRuns =
    ::foundation::core::ArenaRunSet<unsigned short, RunsArena, ::foundation::core::RunOf<int const, 0>>;
using ArenaAddressRuns =
    ::foundation::core::ArenaRunSet<unsigned short, RunsArena, ::foundation::core::RunOf<HoldsBorrow const, 0>>;
static_assert(!Shareable<ArenaWritableRuns> && !Sendable<ArenaWritableRuns>);
static_assert(Shareable<ArenaReadRuns> && Sendable<ArenaReadRuns> && !SendableBeside<ArenaReadRuns>);
static_assert(!Shareable<ArenaAddressRuns> && first_refusal(^^ArenaAddressRuns, Property::Share) == ^^HoldsBorrow);
static_assert(!Synchronized<ArenaReadRuns>, "two threads cannot write the counts of one set");

// Rule 7: a lambda with no capture holds each property.  A capture by
// reference of a plain int holds none: a compiler that hides the capture
// fields gives a closure with unreadable state, and a compiler that shows them
// gives a field int&, which asks a shared write of an int.  A capture by copy
// of an int holds Send exactly when the compiler shows its field, so the guard
// of the unreadable state refuses it on a compiler that hides the field.
consteval bool are_lambdas_checked() {
    int local = 0;
    auto by_reference = [&local] { return local; };
    auto by_copy = [local] { return local; };
    auto empty = [] { return 1; };
    bool const shows_fields =
        ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{^^decltype(by_copy), true}).size()
        == 1;
    return !holds(^^decltype(by_reference), Property::Send) && holds(^^decltype(empty), Property::Send)
        && holds(^^decltype(by_copy), Property::Send) == shows_fields;
}
static_assert(are_lambdas_checked());

// Rule 8: a class holds a property when each part holds it, and the type
// arguments of a specialization count, because an Option keeps its payload in
// bytes.
struct Plain {
    int value = 0;
    double weight = 0.0;
};
static_assert(Sendable<Plain> && Shareable<Plain>);
static_assert(Sendable<::foundation::core::Option<int>> && !Sendable<::foundation::core::Option<int*>>);

// A mutable member makes a class not Shareable, unless two threads can write
// the member (the shared write).
struct MutableCount {
    mutable int count = 0;
};
struct MutableAtomic {
    mutable ::foundation::core::Atomic<int> count{0};
};
static_assert(Sendable<MutableCount> && !Shareable<MutableCount>);
static_assert(Shareable<MutableAtomic>);

// The sums of foundation/core/Choice.h and foundation/core/OneOf.h.  An owning
// sum counts the borrow matches that lend its payload in a mutable unsigned
// char (the lend count), and it states no property.  Two threads cannot write
// a scalar, so that member makes an owning Option, Result and OneOf not
// Shareable.  The payload is Shareable, so the count alone refuses.  Each sum
// is Sendable, and none is Synchronized.  A plain sum, a niche Option and an
// emptied Option, such as an Option of a Box, hold no count, so they are
// Shareable.
enum class SumRefusal : unsigned char {
    Small,
    Large,
};
// A word that only moves.  An Option of it takes the owning form.
struct MovedWord final {
    unsigned long value = 0;

    MovedWord() noexcept = default;
    MovedWord(MovedWord&&) noexcept = default;
    MovedWord& operator=(MovedWord&&) noexcept = default;
    MovedWord(MovedWord const&) = delete("a moved word only moves, so an Option of it takes the owning form");
    MovedWord& operator=(MovedWord const&) = delete("a moved word only moves");
};
using OwnedInt = ::foundation::core::Box<int>;
using CountId = ::foundation::core::Id<struct SumCountTag, unsigned>;
using OwningOption = ::foundation::core::Option<MovedWord>;
using EmptiedOption = ::foundation::core::Option<OwnedInt>;
using OwningResult = ::foundation::core::Result<OwnedInt, SumRefusal>;
using OwningOneOf = ::foundation::core::OneOf<OwnedInt, int>;
using PlainOption = ::foundation::core::Option<int>;
using NicheOption = ::foundation::core::Option<CountId>;
using PlainResult = ::foundation::core::Result<int, SumRefusal>;
using PlainOneOf = ::foundation::core::OneOf<int, double>;

// True when the class that refuses Shareable of the type holds a mutable
// member of the type SumLends, as the slot of an owning sum holds its lend
// count.  Complexity: linear in the members of that class.
consteval bool is_refused_by_a_mutable_count(std::meta::info type) {
    namespace refl = ::foundation::reflect;
    std::meta::info const refusal = first_refusal(type, Property::Share);
    if (refusal == std::meta::info{}) return false;
    std::meta::info const count = std::meta::dealias(^^::foundation::core::detail::SumLends);
    for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{refusal, true})) {
        if (part.is_mutable && std::meta::dealias(part.type) == count) return true;
    }
    return false;
}

static_assert(Sendable<OwnedInt> && Shareable<OwnedInt> && Shareable<CountId>);
static_assert(Sendable<OwningOption> && !Shareable<OwningOption> && !Synchronized<OwningOption>);
static_assert(Sendable<OwningResult> && !Shareable<OwningResult> && !Synchronized<OwningResult>);
static_assert(Sendable<OwningOneOf> && !Shareable<OwningOneOf> && !Synchronized<OwningOneOf>);
static_assert(is_refused_by_a_mutable_count(^^OwningOption) && is_refused_by_a_mutable_count(^^OwningResult)
              && is_refused_by_a_mutable_count(^^OwningOneOf));
static_assert(Sendable<PlainOption> && Shareable<PlainOption> && !Synchronized<PlainOption>);
static_assert(Sendable<NicheOption> && Shareable<NicheOption> && !Synchronized<NicheOption>);
static_assert(Sendable<EmptiedOption> && Shareable<EmptiedOption> && !Synchronized<EmptiedOption>);
static_assert(!is_refused_by_a_mutable_count(^^EmptiedOption));
static_assert(Sendable<PlainResult> && Shareable<PlainResult> && !Synchronized<PlainResult>);
static_assert(Sendable<PlainOneOf> && Shareable<PlainOneOf> && !Synchronized<PlainOneOf>);
static_assert(!is_refused_by_a_mutable_count(^^PlainOption) && !is_refused_by_a_mutable_count(^^NicheOption));

// Rule 1 for a class that states refers_deep{} but copies from a const
// object: the copy would write the target, so the class holds no property.
template <class T>
struct[[= refers_deep{}]] CopiesFromConst {
    T& target;
};
static_assert(!Shareable<CopiesFromConst<int>> && !Sendable<CopiesFromConst<int>>);
// A const first type argument names no target, so the class still refuses.
static_assert(!Shareable<CopiesFromConst<int const>> && !Sendable<CopiesFromConst<int const>>);

// A class whose statement names a const target copies from a const object
// with no writer of the target.  It answers each property as a class that
// states refers{} of the same target does, so the copy admits nothing that a
// reference to const does not.  A named target that is not const refuses, also
// when the first type argument is const.
template <class T>
struct[[= refers{}]] SharedBorrow {
    T& target;
};
template <class T>
struct[[= refers_deep{^^T}]] CopiesStatedTarget {
    T& target;
};
template <class First, class T>
struct[[= refers_deep{^^T}]] CopiesOtherTarget {
    T& target;
};
template <class T>
inline constexpr bool answers_as_shared_borrow_v =
    Sendable<CopiesStatedTarget<T>> == Sendable<SharedBorrow<T>>
    && Shareable<CopiesStatedTarget<T>> == Shareable<SharedBorrow<T>>
    && SendableBeside<CopiesStatedTarget<T>> == SendableBeside<SharedBorrow<T>>
    && SendableOwned<CopiesStatedTarget<T>> == SendableOwned<SharedBorrow<T>>;
static_assert(answers_as_shared_borrow_v<int const> && answers_as_shared_borrow_v<MutableAtomic const>);
static_assert(answers_as_shared_borrow_v<MutableCount const>);
static_assert(Sendable<CopiesStatedTarget<int const>> && !SendableBeside<CopiesStatedTarget<int const>>);
static_assert(!Sendable<CopiesStatedTarget<int>> && !Shareable<CopiesStatedTarget<int>>);
static_assert(!Sendable<CopiesOtherTarget<int const, int>> && !Shareable<CopiesOtherTarget<int const, int>>);
static_assert(Sendable<CopiesOtherTarget<int, int const>>);

// The one reader of the target of a borrow: the type that the statement of
// refers, refers_unique or refers_deep names, or else the first type argument.
// A borrow whose first type argument is const and whose named target is not
// reads as a writer of its target in each rule.
template <class First, class T>
struct[[= refers{^^T}]] RefersOther {
    T& target;
};
template <class First, class T>
struct[[= refers_unique{^^T}]] UniqueOther {
    T& target;
};
static_assert(detail::borrow_target_of(^^CopiesOtherTarget<int const, int>).node.type == ^^int);
static_assert(detail::borrow_target_of(^^CopiesOtherTarget<int const, int>).is_stated);
static_assert(!detail::borrow_target_of(^^CopiesFromConst<int const>).is_stated);
static_assert(detail::borrow_target_of(^^CopiesFromConst<int const>).node.was_const);
static_assert(!detail::borrow_target_of(^^RefersOther<int const, int>).node.was_const);
static_assert(detail::borrow_target_of(^^RefersOther<int, int const>).node.was_const);
static_assert(!detail::borrow_target_of(^^MutableCount).is_found);
static_assert(!Sendable<RefersOther<int const, int>> && Sendable<RefersOther<int, int const>>);
static_assert(!Shareable<UniqueOther<int const, int>> && Sendable<UniqueOther<int const, int>>);
static_assert(Shareable<UniqueOther<int, ::foundation::core::Atomic<int>>>);
static_assert(!Shareable<UniqueOther<::foundation::core::Atomic<int>, int>>);

// The walks of the check of synchronized{} read the same target: a borrow
// whose named target is the owner can write the owner, and a borrow whose
// named target is a plain part that is not const is a plain borrow.  The
// borrow holds no member that reaches its target, so only the reader of the
// target gives the answer.
struct OwnerOfDoors {
    int count = 0;
};
template <class First, class T>
struct[[= refers{^^T}]] NamesTargetOnly {
    int count = 0;
};
static_assert(detail::can_write_owner(^^NamesTargetOnly<OwnerOfDoors const, OwnerOfDoors>, ^^OwnerOfDoors));
static_assert(!detail::can_write_owner(^^NamesTargetOnly<OwnerOfDoors, OwnerOfDoors const>, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^NamesTargetOnly<int const, int>, ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^NamesTargetOnly<int, int const>, ^^OwnerOfDoors));

// An array hides no writer, and neither does a pointer to a pointer or a pointer to an array.
// The const of the target counts, and the const of a pointer does not.
static_assert(detail::can_write_owner(^^OwnerOfDoors* [2], ^^OwnerOfDoors));
static_assert(detail::can_write_owner(^^OwnerOfDoors* const*, ^^OwnerOfDoors));
static_assert(detail::can_write_owner(^^OwnerOfDoors (*)[2], ^^OwnerOfDoors));
static_assert(!detail::can_write_owner(^^OwnerOfDoors const* [2], ^^OwnerOfDoors));
struct HoldsPointers {
    ::foundation::core::FixedArray<int*, 2> counts{};
};
struct HoldsReaders {
    ::foundation::core::FixedArray<int const*, 2> counts{};
};
static_assert(detail::holds_plain_borrow(^^HoldsPointers, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^HoldsPointers[3], ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^HoldsReaders[3], ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^::foundation::core::Atomic<int>* [2], ^^OwnerOfDoors));

// A const hides no writer, because it holds for the bytes of its object, and not for what a
// pointer in them names.  Only the const of the target counts.
static_assert(detail::can_write_owner(^^OwnerOfDoors* const, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^int* const, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^int* const*, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^int* const&, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^HoldsPointers const, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^HoldsPointers const*, ^^OwnerOfDoors));
static_assert(!detail::can_write_owner(^^OwnerOfDoors const* const, ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^int const* const, ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^HoldsReaders const, ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^HoldsReaders const*, ^^OwnerOfDoors));

// A Ref is a shallow borrow, so a const Ref of a written target still writes it.
struct LoanBrand {};
template <class T>
using Loan = ::foundation::core::Ref<T, LoanBrand>;
struct HoldsConstLoans {
    Loan<OwnerOfDoors> const owner;
    Loan<int> const count;
};
struct HoldsConstReaders {
    Loan<OwnerOfDoors const> const owner;
    Loan<int const> const count;
};
static_assert(detail::can_write_owner(^^HoldsConstLoans, ^^OwnerOfDoors));
static_assert(detail::can_write_owner(^^HoldsConstLoans const&, ^^OwnerOfDoors));
static_assert(detail::can_write_owner(^^Loan<OwnerOfDoors* const>, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^HoldsConstLoans, ^^HoldsReaders));
static_assert(!detail::can_write_owner(^^HoldsConstReaders, ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^HoldsConstReaders, ^^HoldsReaders));

// A const owner of the base and a const deep borrow give only const access to what they name.
// An object that they name can still hold a pointer.
static_assert(!detail::can_write_owner(^^::foundation::core::Box<OwnerOfDoors> const, ^^OwnerOfDoors));
static_assert(detail::can_write_owner(^^::foundation::core::Box<OwnerOfDoors>, ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^::foundation::core::Box<int> const, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^::foundation::core::Box<HoldsPointers> const, ^^OwnerOfDoors));
using DeepLink = ::foundation::core::FrameLink<OwnerOfDoors, LoanBrand>;
static_assert(detail::can_write_owner(^^DeepLink, ^^OwnerOfDoors));
static_assert(!detail::can_write_owner(^^DeepLink const, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^DeepLink, ^^HoldsReaders));
static_assert(!detail::holds_plain_borrow(^^DeepLink const&, ^^HoldsReaders));

// The const of an object does not hold for a mutable member, so a write through a const borrow
// reaches it, at each depth.  A mutable Atomic is right, because its steps are atomic.  A mutable
// member of a const object that the nested class holds by value is its own state.
struct HoldsMutableCount {
    MutableCount inner{};
};
struct HoldsMutablePointers {
    mutable ::foundation::core::FixedArray<int const*, 2> counts{};
};
struct HoldsMutableOwner {
    mutable OwnerOfDoors owner{};
};
struct HoldsMutableBox {
    mutable ::foundation::core::Box<OwnerOfDoors> owner;
};
struct HoldsPlainBox {
    ::foundation::core::Box<OwnerOfDoors> owner;
};
static_assert(detail::holds_plain_borrow(^^MutableCount const*, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^MutableCount const&, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^Loan<MutableCount const>, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^HoldsMutableCount const*, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^HoldsMutablePointers const*, ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^MutableAtomic const*, ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^HoldsMutableCount const, ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^HoldsMutablePointers const, ^^OwnerOfDoors));
static_assert(detail::can_write_owner(^^HoldsMutableOwner const&, ^^OwnerOfDoors));
static_assert(detail::can_write_owner(^^HoldsMutableBox const&, ^^OwnerOfDoors));
static_assert(!detail::can_write_owner(^^HoldsPlainBox const&, ^^OwnerOfDoors));
static_assert(detail::names_no_object(^^OwnerOfDoors) && !detail::names_no_object(^^MutableCount));
static_assert(!detail::names_no_object(^^HoldsMutableCount));

// A class that the unit only declares can hold a pointer or a mutable member, so each walk counts
// it as a writer, also when it is const and also in an owner.
struct NeverDefined;
static_assert(detail::holds_plain_borrow(^^NeverDefined*, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^NeverDefined const*, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^Loan<NeverDefined const>, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^::foundation::core::Box<NeverDefined> const, ^^OwnerOfDoors));
static_assert(detail::can_write_owner(^^NeverDefined&, ^^OwnerOfDoors));
static_assert(detail::can_write_owner(^^NeverDefined const&, ^^OwnerOfDoors));

// A pointer to const void can name an object of each class, so it counts as a plain borrow.
static_assert(detail::holds_plain_borrow(^^void*, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^void const*, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^void const* const*, ^^OwnerOfDoors));
static_assert(!detail::holds_plain_borrow(^^std::byte const*, ^^OwnerOfDoors));

// A class can keep the object of its type argument as a number, which no member names.  The
// mark tells it, and a class that holds such a class reaches the object too.
template <class T>
struct[[= by_arguments{}]] KeepsByNumber {
    std::uint64_t number = 0;
};
struct HoldsKeepers {
    KeepsByNumber<int*> counts{};
    KeepsByNumber<OwnerOfDoors*> owners{};
};
static_assert(detail::can_write_owner(^^KeepsByNumber<OwnerOfDoors*>, ^^OwnerOfDoors));
static_assert(!detail::can_write_owner(^^KeepsByNumber<OwnerOfDoors const*>, ^^OwnerOfDoors));
static_assert(detail::can_write_owner(^^HoldsKeepers, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^KeepsByNumber<int*>, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^HoldsKeepers, ^^OwnerOfDoors));

// A cell of a ring owns its value from the push to the pop.  The value of a BoxCell names the
// block that the cell owns, so its pointer names no part of the owner.  A cell with a raw
// pointer, or with a class that holds one, owns no block behind it.  A BoxCell outside of such a
// cell is a place of the nested class itself, and its pointer counts.
class RingAuthority;
using OwnedBlock = ::foundation::core::BoxCell<OwnerOfDoors, RingAuthority>;
static_assert(!detail::holds_plain_borrow(^^::foundation::core::RingCells<OwnedBlock, 4>, ^^HoldsReaders));
static_assert(!detail::holds_plain_borrow(^^::foundation::core::RingCell<OwnedBlock>, ^^HoldsReaders));
static_assert(detail::holds_plain_borrow(^^::foundation::core::RingCells<int*, 4>, ^^HoldsReaders));
static_assert(detail::holds_plain_borrow(^^::foundation::core::RingCells<HoldsPointers, 4>, ^^HoldsReaders));
static_assert(!detail::holds_plain_borrow(^^::foundation::core::RingCells<HoldsReaders, 4>, ^^OwnerOfDoors));
static_assert(detail::holds_plain_borrow(^^OwnedBlock[4], ^^HoldsReaders));
static_assert(detail::holds_plain_borrow(^^OwnedBlock, ^^HoldsReaders));
static_assert(detail::holds_plain_borrow(^^::foundation::core::RingCell<int*>, ^^HoldsReaders));

// The control of the fixtures neg_synchronized_nested_array_of_owners and
// neg_synchronized_nested_array_of_plain_borrows: a class of their shape, whose nested class
// holds one cell of a ring with a box in it.  The door of the nested class takes no proof, and
// the check admits the class, because the cell owns the block that the pointer of the box names.
class[[= synchronized{}]] CountsBesideACell {
public:
    CountsBesideACell() = default;
    CountsBesideACell(CountsBesideACell const&) = delete("a count of two threads does not copy");
    CountsBesideACell& operator=(CountsBesideACell const&) = delete("a count of two threads does not copy");

    class Handle {
        ::foundation::core::RingCell<OwnedBlock> cell_{};
        int uses_ = 0;

    public:
        void count_use() noexcept { ++uses_; }
    };

private:
    int count_ = 0;
};
static_assert(Synchronized<CountsBesideACell>);

// A class whose parts are Synchronized is a target that two threads can
// write.  EndpointClaim holds one Atomic of the base.
struct ClaimRef {
    ::foundation::EndpointClaim& claim;
};
static_assert(Sendable<ClaimRef>);

// A class that states shareable{} states only the read of two threads
// through a reference to const.  A plain member gives no shared write, so a
// reference to it that is not const moves to no other thread, and a
// reference to const does.
struct[[= shareable{}]] ReadMostly {
    int count = 0;
};
struct WritesReadMostly {
    ReadMostly& written;
};
struct ReadsReadMostly {
    ReadMostly const& read;
};
static_assert(Shareable<ReadMostly> && !Synchronized<ReadMostly>);
static_assert(first_synchronized_refusal(^^ReadMostly) == ^^int);
static_assert(!Sendable<WritesReadMostly> && Sendable<ReadsReadMostly>);

// The shared write: a class is Synchronized when each part is Synchronized or
// is const and Shareable.  A plain scalar, a reference member and a mutable
// plain member are not.
struct CountWithLimit {
    ::foundation::core::Atomic<int> count{0};
    int const limit = 8;
};
struct CountWithPlainLimit {
    ::foundation::core::Atomic<int> count{0};
    int limit = 8;
};
struct CountWithReference {
    ::foundation::core::Atomic<int> count{0};
    int const& limit;
};
static_assert(Synchronized<::foundation::core::Atomic<int>> && Synchronized<::foundation::EndpointClaim>);
static_assert(Synchronized<::foundation::core::Atomic<int, ::foundation::core::Counter>>);
static_assert(Synchronized<CountWithLimit> && Synchronized<::foundation::core::Atomic<int>[4]>);
static_assert(!Synchronized<int> && !Synchronized<CountWithPlainLimit> && !Synchronized<CountWithReference>);
static_assert(!Synchronized<MutableCount> && Synchronized<MutableAtomic>);
// The refusal names the first part that refuses: a scalar, or the class that
// holds a reference.
static_assert((first_synchronized_refusal(^^int) == ^^int)&&(first_synchronized_refusal(^^CountWithPlainLimit)
                                                             == ^^int));
static_assert(first_synchronized_refusal(^^CountWithReference) == ^^CountWithReference);
static_assert(first_synchronized_refusal(^^CountWithLimit) == std::meta::info{});
// The walk judges the scalars of a class before it reads a member class, so the refusal
// names the long and not the int of the member class.
struct LongBesideCount {
    long total = 0;
    ReadMostly reads{};
};
static_assert(first_synchronized_refusal(^^LongBesideCount) == ^^long);
// A goal of a property is a node in the region with the number of the property, so each
// property has a region of its own, and the room holds each region.
static_assert(static_cast<unsigned char>(Property::SendOwned) < ::foundation::core::detail::walk_region_room);
static_assert(static_cast<unsigned char>(::foundation::core::detail::WalkRegion::fifth) + 1
              == ::foundation::core::detail::walk_region_room);
// The walk engine lists no scalar and no vector type, so the walk judges each of them before
// the list.  Two plain writes of a vector race too.
using FourLanes = float __attribute__((vector_size(16)));
struct HoldsLanes {
    ::foundation::core::Atomic<int> count{0};
    FourLanes lanes{};
};
static_assert(!Synchronized<HoldsLanes> && !Synchronized<HoldsLanes[2]>);
static_assert(!Sendable<HoldsLanes> && !Shareable<HoldsLanes> && !SendableBeside<HoldsLanes>);
static_assert(!SendableOwned<HoldsLanes> && !SendableOwned<HoldsLanes[2]> && !SendableOwned<FourLanes>);
static_assert(Synchronized<::foundation::core::Atomic<int>[2][3]> && !Synchronized<int[2][3]>);

// An empty base, such as the Pinned mark of a class that does not move, holds
// no state, so it does not stop the shared write of the class.
struct EmptyMark {};
struct PinnedCount : EmptyMark {
    ::foundation::core::Atomic<int> count{0};
};
static_assert(Synchronized<EmptyMark> && Synchronized<PinnedCount>);

// A class that states synchronized{} orders its private parts in its own
// code, so a private plain member passes the check.  Each part that is not
// private is Synchronized, or is const and Shareable.  The statement states
// the read of two threads too.
class[[= synchronized{}]] OrdersItsCount {
public:
    ::foundation::core::Atomic<int> calls{0};
    int const limit = 8;

private:
    int count_ = 0;
};
static_assert(Synchronized<OrdersItsCount> && Shareable<OrdersItsCount> && Sendable<OrdersItsCount>);
static_assert(first_synchronized_refusal(^^OrdersItsCount) == std::meta::info{});

// Doors of a synchronized class, the controls.  A class with a plain
// private part keeps each door: a door that takes its key, a const door, a
// static door that takes its key or reaches no object, a template door that
// takes its key, and a claim door that gives its key.  The key is a member
// class that states thread_bound{}, so it is tied to the class (the proof of a
// door).  Its constructor is private, and the claim door is its one caller:
// one atomic exchange gives the key to one thread for the life of the count
// (the build of a token).
class[[= synchronized{}]] KeyedCount {
public:
    class[[= thread_bound{}]][[= not_shareable{}]] Key final {
        Key() noexcept {}
        friend class KeyedCount;

    public:
        Key(Key const&) = delete("a key names the one holder of the count");
        Key& operator=(Key const&) = delete("a key names the one holder of the count");
        ~Key() = default;
    };

    KeyedCount() = default;
    KeyedCount(KeyedCount const&) = delete("a count of two threads does not copy");
    KeyedCount& operator=(KeyedCount const&) = delete("a count of two threads does not copy");

    void add(Key& /*key*/) noexcept { ++count_; }
    [[nodiscard]] int read() const noexcept { return count_; }
    static void reset(Key& /*key*/, KeyedCount& count) noexcept { count.count_ = 0; }
    [[nodiscard]] static int twice(int value) noexcept { return 2 * value; }
    template <class Body>
    void visit(Key& /*key*/, Body&& body) noexcept {
        body(count_);
    }
    [[nodiscard]] Key claim() noexcept {
        if (is_key_claimed_.exchange_acq_rel(true)) ::foundation::core::fatal("a second claim of the key of a count");
        return Key{};
    }

private:
    ::foundation::core::Atomic<bool> is_key_claimed_{false};
    int count_ = 0;
};
static_assert(Synchronized<KeyedCount>);

// Nested classes, the control of a template.  A nested class template
// counts through its instance for the probe brand, and its door that takes
// the key of the class holds the rule.  The deleted form of a drain is an
// overload that is no template, which the check skips.  The fixture
// neg_synchronized_deleted_template_door refuses the template form, and
// neg_synchronized_nested_template_door refuses a lane with no key.
class[[= synchronized{}]] KeyedLanes {
public:
    class[[= thread_bound{}]][[= not_shareable{}]] Key final {
        Key() noexcept {}
        friend class KeyedLanes;

    public:
        Key(Key const&) = delete("a key names the one holder of the lanes");
        Key& operator=(Key const&) = delete("a key names the one holder of the lanes");
        ~Key() = default;
    };

    template <class Scope>
    class Lane {
        int& count_;

        explicit Lane(int& count) noexcept : count_{count} {}
        friend class KeyedLanes;

    public:
        void bump(Key& /*key*/) noexcept { ++count_; }
    };

    KeyedLanes() = default;
    KeyedLanes(KeyedLanes const&) = delete("lanes of two threads do not copy");
    KeyedLanes& operator=(KeyedLanes const&) = delete("lanes of two threads do not copy");

    void drain(Key const&) = delete("a drain of the lanes takes the key of the lanes by a reference that is not const");

    [[nodiscard]] Key claim() noexcept {
        if (is_key_claimed_.exchange_acq_rel(true)) ::foundation::core::fatal("a second claim of the key of lanes");
        return Key{};
    }

private:
    ::foundation::core::Atomic<bool> is_key_claimed_{false};
    int count_ = 0;
};
static_assert(Synchronized<KeyedLanes>);

// Nested classes, the control of a borrow.  A nested probe holds a
// reference to the count of hits, which two threads can write, so its door
// needs no proof, also beside the plain part of the class.  A reference to
// the plain part refuses (the fixture neg_synchronized_nested_part_reference).
class[[= synchronized{}]] CountsHits {
public:
    class Probe {
        ::foundation::core::Atomic<int>& hits_;

        explicit Probe(::foundation::core::Atomic<int>& hits) noexcept : hits_{hits} {}
        friend class CountsHits;

    public:
        void hit() noexcept { static_cast<void>(hits_.fetch_add_acq_rel(1)); }
    };

    // A nested reader holds a reference to a class that states
    // synchronized{}, whose own check reads its doors, so the borrow writes
    // no plain part and its door needs no proof.
    class KeyedReader {
        KeyedCount& keyed_;

        explicit KeyedReader(KeyedCount& keyed) noexcept : keyed_{keyed} {}
        friend class CountsHits;

    public:
        [[nodiscard]] int read() const noexcept { return keyed_.read(); }
    };

    CountsHits() = default;
    CountsHits(CountsHits const&) = delete("a count of two threads does not copy");
    CountsHits& operator=(CountsHits const&) = delete("a count of two threads does not copy");

    [[nodiscard]] int limit() const noexcept { return limit_; }

private:
    ::foundation::core::Atomic<int> hits_{0};
    int limit_ = 8;
};
static_assert(Synchronized<CountsHits>);

// The build of a token.  A key that each thread can build is open: an empty
// aggregate, an aggregate whose one closed part has a default member
// initializer, a class with a public constructor template, and a class that
// can inherit a public constructor of its base.  A class whose public
// constructors are a copy and a move constructor is a key.  A constructor
// that takes such a key by reference is gated, and so is an aggregate of two
// closed parts.  A reference to a class that each thread can build gates
// nothing.
struct[[= thread_bound{}]][[= not_shareable{}]] OpenKey final {};
struct ClosedKey final {
    ClosedKey(ClosedKey const&) noexcept {}

private:
    ClosedKey() noexcept {}
};
struct InitializedKey;
class InitializedPart final {
    InitializedPart() noexcept {}
    friend struct InitializedKey;

public:
    InitializedPart(InitializedPart const&) noexcept {}
};
struct[[= thread_bound{}]][[= not_shareable{}]] InitializedKey final {
    InitializedPart part = InitializedPart{};
};
struct[[= thread_bound{}]][[= not_shareable{}]] TemplateKey final {
    template <class Value>
    explicit TemplateKey(Value /*value*/) noexcept {}
};
struct KeyBase {
    explicit KeyBase(int /*value*/) noexcept {}
};
struct[[= thread_bound{}]][[= not_shareable{}]] InheritingKey final : KeyBase {
    using KeyBase::KeyBase;
};
struct[[= thread_bound{}]][[= not_shareable{}]] GatedKey final {
    GatedKey(ClosedKey const& /*key*/, int /*value*/) noexcept {}
    GatedKey(GatedKey const&) = delete("a gated key does not copy");
};
struct[[= thread_bound{}]][[= not_shareable{}]] ClosedParts final {
    GatedKey first;
    KeyedCount::Key second;
};
struct GatedHolder final {
    explicit GatedHolder(ClosedKey /*key*/) noexcept {}
};
struct[[= thread_bound{}]][[= not_shareable{}]] BorrowsHolder final {
    explicit BorrowsHolder(GatedHolder& /*holder*/) noexcept {}
    BorrowsHolder(BorrowsHolder const&) = delete("a borrow of a holder does not copy");
};
struct WriterRole {};
struct WriterBrand {};
static_assert(!detail::is_door_token(^^OpenKey) && !detail::is_door_token(^^TemplateKey));
static_assert(!detail::is_door_token(^^InheritingKey) && !detail::is_door_token(^^InitializedKey));
static_assert(detail::is_closed_class(^^GatedHolder, detail::closed_walk_depth)
              && detail::has_public_maker(^^GatedHolder));
static_assert(!detail::is_door_token(^^BorrowsHolder));
static_assert(detail::is_closed_class(^^ClosedKey, detail::closed_walk_depth)
              && !detail::has_public_maker(^^ClosedKey));
static_assert(detail::is_door_token(^^GatedKey) && detail::is_door_token(^^ClosedParts));
static_assert(detail::is_door_token(^^KeyedCount::Key));
static_assert(detail::is_door_token(^^::foundation::core::SoleWriter<WriterRole, WriterBrand>));
static_assert(detail::is_open_token_of(^^OpenKey, ^^OpenKey) && !detail::is_open_token_of(^^GatedKey, ^^GatedKey));

// A class of one owner thread does not move and is not a target of a shared
// write, but a read through a reference to const is safe when its parts are.
// The same holds for a class that holds it.  A reference to const of it is
// Sendable, and a reference that is not const is not.
struct[[= thread_bound{}]] OwnerThreadCount {
    ::foundation::core::Atomic<int> count{0};
};
struct HoldsOwnerThreadCount {
    OwnerThreadCount owned{};
};
struct ReadsOwnerThreadCount {
    OwnerThreadCount const& read;
};
struct WritesOwnerThreadCount {
    OwnerThreadCount& written;
};
static_assert(!Sendable<OwnerThreadCount> && Shareable<OwnerThreadCount> && !Synchronized<OwnerThreadCount>);

// An Atomic is a cell of its payload: it holds each property, the shared
// write included, exactly when its payload is Sendable.  So a cell of an
// address of a plain object, or of a reference to an object of one owner
// thread, moves no such object to another thread.
static_assert(Synchronized<::foundation::core::Atomic<int>> && Sendable<::foundation::core::Atomic<int>>);
static_assert(!Synchronized<::foundation::core::Atomic<int*>> && !Shareable<::foundation::core::Atomic<int*>>
              && !Sendable<::foundation::core::Atomic<int*>>);
static_assert(!SendableBeside<::foundation::core::Atomic<int*>> && SendableBeside<::foundation::core::Atomic<int>>);
static_assert(!Sendable<HoldsOwnerThreadCount> && Shareable<HoldsOwnerThreadCount>);
static_assert(!Synchronized<HoldsOwnerThreadCount>);
static_assert(Sendable<ReadsOwnerThreadCount> && !Sendable<WritesOwnerThreadCount>);

// The Tally of the base holds a count cell, so two threads can add to it.
static_assert(Synchronized<::foundation::core::Tally> && Sendable<::foundation::core::Tally const&>);

// A proof of the one writer moves to no other thread for a share: two threads
// do not read one proof, so it is not Shareable.  The check file of
// Permission.h and test_core_atomic check the same facts of a Permission and a
// SoleWriter.
struct TokenRole {};
using WriterProof = ::foundation::SoleWriterProof<Plain, TokenRole>;
template <class Held>
struct HoldsOne {
    Held held;
};
static_assert(!Shareable<WriterProof> && !Synchronized<WriterProof>);

// A tag type that is only declared holds each property as a type argument
// that rule 8 reads, as for an Id over a tag that its spelling declares.
struct DeclaredTag;
template <class Tag>
struct Tagged {
    int value = 0;
};
static_assert(Sendable<Tagged<DeclaredTag>>);
using ElaboratedId = ::foundation::core::Id<struct ElaboratedTag, unsigned>;
static_assert(Sendable<ElaboratedId> && Shareable<ElaboratedId>);

// A type argument of an owner is a part, because the owner holds an object of
// it (rule 6).  So a Box of a class that is only declared holds no property,
// and a Box of a complete class holds what the class holds.
struct DeclaredPayload;
using DeclaredBox = ::foundation::core::Box<DeclaredPayload>;
static_assert(!Sendable<DeclaredBox> && !Shareable<DeclaredBox> && !SendableBeside<DeclaredBox>);
static_assert(first_refusal(^^DeclaredBox, Property::Send) == ^^DeclaredPayload);
static_assert(Sendable<::foundation::core::Box<Plain>> && Shareable<::foundation::core::Box<Plain>>);
static_assert(!Sendable<::foundation::core::Box<OwnerThreadCount>>);

// A class can name an incomplete class as a tag and hold a part that reaches
// it.  The tag holds each property, and the part still refuses, whichever of
// the two the walk reads first.  The walk reads the last part first, and the
// type arguments before the parts.
struct PartBeforeTag {
    Tagged<DeclaredPayload> tag;
    DeclaredBox box;
};
struct TagBeforePart {
    DeclaredBox box;
    Tagged<DeclaredPayload> tag;
};
template <class T>
struct ArgumentBeforePart {
    ::foundation::core::Box<T> box;
};
static_assert(!Sendable<PartBeforeTag> && !Shareable<PartBeforeTag> && !SendableBeside<PartBeforeTag>
              && !SendableOwned<PartBeforeTag>);
static_assert(!Sendable<TagBeforePart> && !Shareable<TagBeforePart> && !SendableBeside<TagBeforePart>
              && !SendableOwned<TagBeforePart>);
static_assert(!Sendable<ArgumentBeforePart<DeclaredPayload>> && !Shareable<ArgumentBeforePart<DeclaredPayload>>
              && !SendableBeside<ArgumentBeforePart<DeclaredPayload>>
              && !SendableOwned<ArgumentBeforePart<DeclaredPayload>>);
static_assert(first_refusal(^^TagBeforePart, Property::Send) == ^^DeclaredPayload);
static_assert(first_refusal(^^ArgumentBeforePart<DeclaredPayload>, Property::SendOwned) == ^^DeclaredPayload);

// A Ref of an incomplete class asks for a read by two threads, and the tag of
// the class that holds it answers no such question.
template <class T>
struct ArgumentBeforeRef {
    ::foundation::core::Ref<T const, ViewBrand> ref;
};
static_assert(!Shareable<ArgumentBeforeRef<DeclaredPayload>> && !Sendable<ArgumentBeforeRef<DeclaredPayload>>);

// The controls: a complete class answers as a tag and as a part alike, and a
// tag alone still holds each property.
static_assert(Sendable<ArgumentBeforePart<Plain>> && Shareable<ArgumentBeforePart<Plain>>);
static_assert(Shareable<ArgumentBeforeRef<Plain>> && Sendable<ArgumentBeforeRef<Plain>>);
static_assert(!Sendable<ArgumentBeforePart<OwnerThreadCount>>);
static_assert(Sendable<Tagged<DeclaredPayload>> && Shareable<Tagged<DeclaredPayload>>
              && SendableOwned<Tagged<DeclaredPayload>>);

// A type that reaches itself through an owner ends the walk.
struct Node {
    ::foundation::core::Option<::foundation::core::Box<Node>> next;
};
static_assert(Sendable<Node>);

// The value beside its sender: each target of a reference, of refers and of
// refers_unique is Synchronized, also a target that is const.  An owner, a
// statement of sendable and a statement of by_arguments work as for Send.
using IntReads = ::foundation::core::View<int const>;
static_assert(Sendable<IntReads> && !SendableBeside<IntReads>);
static_assert(Sendable<ConstRef> && !SendableBeside<ConstRef> && !SendableBeside<PlainRef>);
static_assert(SendableBeside<AtomicRef> && SendableBeside<int> && SendableBeside<Node>);
static_assert(Sendable<IntRun> && !SendableBeside<IntRun> && !SendableBeside<IntRows>);
static_assert(SendableBeside<StatedSend> && !SendableBeside<RefusedSend> && !SendableBeside<OwnerThreadCount>);
static_assert(SendableBeside<Owner<int>> && !SendableBeside<Owner<int*>> && !SendableBeside<OwnerOfTwo<int, int*>>);
static_assert(SendableBeside<::foundation::core::Box<int>>);

// An object that two threads can write can hold a borrow of a plain object: a
// Ref in a cell, or a View in a const member.  Beside its sender it refuses, and
// so does a Ref of it.
using RefInCell = ::foundation::core::Atomic<::foundation::core::Option<::foundation::core::Ref<int const, ViewBrand>>>;
struct ViewInConstMember {
    IntReads const reads;
};
static_assert(Synchronized<RefInCell> && !SynchronizedBeside<RefInCell>);
static_assert(Synchronized<ViewInConstMember> && !SynchronizedBeside<ViewInConstMember>);
static_assert(SynchronizedBeside<::foundation::core::Atomic<int>> && SynchronizedBeside<CountWithLimit>);
static_assert(SynchronizedBeside<OrdersItsCount> && !SynchronizedBeside<int>);
static_assert(Sendable<::foundation::core::Ref<RefInCell const, ViewBrand>>
              && !SendableBeside<::foundation::core::Ref<RefInCell const, ViewBrand>>);
static_assert(first_synchronized_beside_refusal(^^RefInCell) == std::meta::dealias(^^RefInCell));

// A cell of a node holds a Ref of a node of the same class, to const or not, and
// two classes hold a Ref of each other.  The walk of a class asks for the class
// again there, and it ends.  A plain int in the class still refuses.
template <class Target>
using LinkCell = ::foundation::core::Atomic<::foundation::core::Option<::foundation::core::Ref<Target, ViewBrand>>>;
struct ReadsNextNode {
    LinkCell<ReadsNextNode const> next{::foundation::core::none};
    ::foundation::core::Atomic<int> value{0};
};
struct WritesNextNode {
    LinkCell<WritesNextNode> next{::foundation::core::none};
    ::foundation::core::Atomic<int> value{0};
};
struct PlainNode {
    LinkCell<PlainNode> next{::foundation::core::none};
    int value = 0;
};
struct RightNode;
struct LeftNode {
    LinkCell<RightNode> right{::foundation::core::none};
};
struct RightNode {
    LinkCell<LeftNode> left{::foundation::core::none};
};
struct PlainRightNode;
struct LeftOfPlainNode {
    LinkCell<PlainRightNode> right{::foundation::core::none};
};
struct PlainRightNode {
    LinkCell<LeftOfPlainNode> left{::foundation::core::none};
    int value = 0;
};
static_assert(SynchronizedBeside<ReadsNextNode> && SynchronizedBeside<WritesNextNode>);
static_assert(SendableBeside<::foundation::core::Ref<ReadsNextNode const, ViewBrand>>);
static_assert(SynchronizedBeside<LeftNode> && SynchronizedBeside<RightNode>);
static_assert(!Synchronized<PlainNode> && !SendableBeside<::foundation::core::Ref<PlainNode const, ViewBrand>>);
static_assert(!Synchronized<LeftOfPlainNode> && !Synchronized<PlainRightNode>);

consteval bool are_refs_checked_beside() {
    ::foundation::core::Atomic<int> cell{0};
    int const plain = 0;
    return holds(^^decltype(::foundation::core::to(cell)), Property::SendBeside)
        && holds(^^decltype(::foundation::core::to(plain)), Property::Send)
        && !holds(^^decltype(::foundation::core::to(plain)), Property::SendBeside);
}
static_assert(are_refs_checked_beside());

// The value that outlives its sender: each reference and each class that
// refers to an object refuses, also a reference to an Atomic.  An owner holds
// it when the object that it owns holds it, and a statement of sendable wins
// as it does for Send.
static_assert(Sendable<IntReads> && !SendableOwned<IntReads> && !SendableOwned<IntRun>);
static_assert(Sendable<AtomicRef> && !SendableOwned<AtomicRef> && !SendableOwned<ConstRef>);
static_assert(!SendableOwned<int const&> && !SendableOwned<CopiesFromConst<int>> && !SendableOwned<int*>);
static_assert(SendableOwned<int> && SendableOwned<Plain> && SendableOwned<Node> && SendableOwned<StatedSend>);
static_assert(SendableOwned<::foundation::core::Box<int>> && !SendableOwned<::foundation::core::Box<IntReads>>);
static_assert(SendableOwned<::foundation::core::BoxWord<Plain, DeclaredAuthority>>);
static_assert(SendableOwned<::foundation::core::Atomic<int>> && !SendableOwned<RefusedSend>);
static_assert(first_refusal(^^HoldsOne<IntReads>, Property::SendOwned) == std::meta::dealias(^^IntReads));
consteval bool are_refs_owned() {
    ::foundation::core::Atomic<int> cell{0};
    return holds(^^decltype(::foundation::core::to(cell)), Property::Send)
        && !holds(^^decltype(::foundation::core::to(cell)), Property::SendOwned);
}
static_assert(are_refs_owned());

// The opaque types: a class that is only declared holds what the statement of
// its registry gives.  A definition must hold each property that its
// statement gives, so the definition of StatedWithBorrow, whose reference
// refuses Share, disagrees with its statement.
struct OpaqueHandle;
struct UnstatedHandle;
struct StatedPlain {
    int value = 0;
};
struct StatedWithBorrow {
    int& target;
};
struct StatedWithCellBorrow {
    ::foundation::core::Atomic<int>& cell;
};
namespace transfer_facts {
// No thread writes the handle after its build.
inline constexpr opaque_facts opaque_handle{.type = ^^OpaqueHandle, .is_sendable = true, .is_shareable = true};
// The class holds one int.
inline constexpr opaque_facts stated_plain{.type = ^^StatedPlain, .is_sendable = true, .is_shareable = true};
// A statement that the definition of the class refuses.
inline constexpr opaque_facts stated_with_borrow{.type = ^^StatedWithBorrow, .is_shareable = true};
// A statement of Send that the definition refuses, because its reference to
// an Atomic can outlive the cell (the value that outlives its sender).
inline constexpr opaque_facts stated_with_cell_borrow{.type = ^^StatedWithCellBorrow, .is_sendable = true};
inline constexpr opaque_seal seal{.count = 4};
}  // namespace transfer_facts
struct ReadsOpaque {
    OpaqueHandle const& handle;
};
struct WritesOpaque {
    OpaqueHandle& handle;
};
struct ReadsUnstated {
    UnstatedHandle const& handle;
};
static_assert(Sendable<ReadsOpaque> && Shareable<ReadsOpaque> && !SendableBeside<ReadsOpaque>);
static_assert(!Sendable<WritesOpaque>, "the statement does not state that two threads can write the handle");
static_assert(!Sendable<ReadsUnstated> && first_refusal(^^ReadsUnstated, Property::Send) == ^^UnstatedHandle);
// An owner of a class that is only declared holds what the statement gives.
static_assert(Sendable<::foundation::core::Box<OpaqueHandle>> && Shareable<::foundation::core::Box<OpaqueHandle>>);
static_assert(!Sendable<::foundation::core::Box<UnstatedHandle>>);
static_assert(Sendable<ArgumentBeforePart<OpaqueHandle>> && Shareable<ArgumentBeforePart<OpaqueHandle>>);
static_assert(!Sendable<ArgumentBeforePart<UnstatedHandle>>);
static_assert(holds_its_statement(^^StatedPlain) && !holds_its_statement(^^StatedWithBorrow));
static_assert(Sendable<StatedWithCellBorrow> && SendableBeside<StatedWithCellBorrow>
              && !holds_its_statement(^^StatedWithCellBorrow));
static_assert(!holds_its_statement(^^Plain), "a class with no statement holds none");

// The constructors of static storage.  A class passes when each constructor
// is consteval, takes a key tied to the class, or takes only classes whose
// parts pass.  A ClosedTextKey is closed: only its owner builds one.  An
// OpenTextKey is not, so it ties nothing.
class ConstantSite {
public:
    consteval explicit ConstantSite(int line) noexcept : line_{line} {}
    [[nodiscard]] constexpr int line() const noexcept { return line_; }

private:
    int line_ = 0;
};
class LooseSite {
public:
    constexpr explicit LooseSite(int line) noexcept : line_{line} {}
    [[nodiscard]] constexpr int line() const noexcept { return line_; }

private:
    int line_ = 0;
};
template <class Owner>
class ClosedTextKey {
    friend Owner;
    constexpr ClosedTextKey() noexcept {}
};
template <class Owner>
class OpenTextKey {
public:
    constexpr OpenTextKey() noexcept {}
};
class TextOfASite {
public:
    constexpr explicit TextOfASite(ConstantSite const& site) noexcept : line_{site.line()} {}

private:
    int line_ = 0;
};
class TextOfALooseSite {
public:
    constexpr explicit TextOfALooseSite(LooseSite const& site) noexcept : line_{site.line()} {}

private:
    int line_ = 0;
};
class TextOfAClosedKey {
public:
    constexpr TextOfAClosedKey(int word, ClosedTextKey<TextOfAClosedKey> const&) noexcept : word_{word} {}

private:
    int word_ = 0;
};
class TextOfAnOpenKey {
public:
    constexpr TextOfAnOpenKey(int word, OpenTextKey<TextOfAnOpenKey> const&) noexcept : word_{word} {}

private:
    int word_ = 0;
};
struct AggregateText {
    int word = 0;
};
// A caller writes a public member, and a member function that is not const
// writes what it takes, so each of them opens the class.  A const reader does
// not.  The Site arm reads the parts of the class of a parameter too.
class PublicLine {
public:
    consteval PublicLine() noexcept {}
    int line = 0;
};
class WritingLine {
public:
    consteval WritingLine() noexcept {}
    constexpr void set(int line) noexcept { line_ = line; }

private:
    int line_ = 0;
};
class ReadingLine {
public:
    consteval ReadingLine() noexcept {}
    [[nodiscard]] constexpr int line() const noexcept { return line_; }

private:
    int line_ = 0;
};
class TextOfAPublicLine {
public:
    constexpr explicit TextOfAPublicLine(PublicLine const& site) noexcept : line_{site.line} {}

private:
    int line_ = 0;
};
static_assert(first_open_static_part(^^ConstantSite, static_walk_depth) == std::meta::info{});
static_assert(first_open_static_part(^^TextOfASite, static_walk_depth) == std::meta::info{});
static_assert(first_open_static_part(^^TextOfAClosedKey, static_walk_depth) == std::meta::info{});
static_assert(first_open_static_part(^^ReadingLine, static_walk_depth) == std::meta::info{});
static_assert(first_open_static_part(^^LooseSite, static_walk_depth) != std::meta::info{});
static_assert(first_open_static_part(^^TextOfALooseSite, static_walk_depth) != std::meta::info{});
static_assert(first_open_static_part(^^TextOfAnOpenKey, static_walk_depth) != std::meta::info{});
static_assert(first_open_static_part(^^AggregateText, static_walk_depth) == ^^AggregateText);
static_assert(first_open_static_part(^^PublicLine, static_walk_depth) != std::meta::info{});
static_assert(first_open_static_part(^^WritingLine, static_walk_depth) != std::meta::info{});
static_assert(first_open_static_part(^^TextOfAPublicLine, static_walk_depth) != std::meta::info{});

// GCC 16 gives no query for consteval, so is_consteval_function reads the
// word in the text of display_string_of.  The pins fail when that text
// changes, and StaticText, whose literal form is consteval, then refuses.
consteval std::meta::info first_constructor_of(std::meta::info type) {
    return ::foundation::reflect::find_member(type, std::meta::access_context::unprivileged(),
                                              [](std::meta::info member) { return std::meta::is_constructor(member); });
}
static_assert(is_consteval_function(first_constructor_of(^^ConstantSite)),
              "display_string_of of a consteval constructor holds the word consteval");
static_assert(!is_consteval_function(first_constructor_of(^^LooseSite)),
              "display_string_of of a constexpr constructor holds no word consteval");
static_assert(first_open_static_part(^^::foundation::core::StaticText, static_walk_depth) == std::meta::info{},
              "each constructor of StaticText passes the check of refers_static{}");

// The holder of a const object writes a cell in it through a mutable member, through a
// borrow or a pointer that is not const, or through a number that names the cell
// (first_writable_cell).  Else const protects the cell.
struct CellBrand final {};
using Cell = ::foundation::core::Atomic<int>;
struct HoldsACell {
    Cell cell{0};
};
struct HoldsAMutableCell {
    mutable Cell cell{0};
};
struct NamesACell {
    HoldsACell& holder;
};
struct[[= synchronized{}]] ShowsNoCell {};
// A const door of the class can write the run, which shows no cell.
struct[[= synchronized{}]] KeepsARunBesideACell {
private:
    Cell cell_{0};
    ::foundation::core::View<int> const run_{};
};
struct[[= synchronized{}]] ShowsItsCell {
private:
    Cell cell_{0};
    int const limit_ = 1;
};
template <class T>
consteval bool writes_as_const() {
    return first_writable_cell(^^T const&, NondetTag::Held) != std::meta::info{};
}
template <class T>
consteval bool writes() {
    return first_writable_cell(^^T&, NondetTag::Held) != std::meta::info{};
}
static_assert(writes<Cell>() && writes<HoldsACell>() && writes<ShowsItsCell>());
static_assert(!writes_as_const<Cell>() && !writes_as_const<HoldsACell>() && !writes_as_const<ShowsItsCell>());
static_assert(writes_as_const<HoldsAMutableCell>() && writes_as_const<NamesACell>());
static_assert(writes_as_const<ShowsNoCell>() && writes_as_const<KeepsARunBesideACell>());
static_assert(writes_as_const<::foundation::core::Ref<Cell, CellBrand>>());
static_assert(!writes_as_const<::foundation::core::Ref<Cell const, CellBrand>>());
static_assert(writes_as_const<::foundation::core::View<Cell>>());
static_assert(!writes_as_const<::foundation::core::View<Cell const>>());
static_assert(writes_as_const<::foundation::core::Box<Cell>>());
// A tally adds through const to a word that a number names.
static_assert(writes_as_const<::foundation::SlotOffset<unsigned long long>>());
static_assert(writes_as_const<::foundation::ShardedTally>());
// A value, a pointer and a type that is const itself give the access of their object.
static_assert(first_writable_cell(^^Cell*, NondetTag::Absent) == ^^::foundation::core::Atomic<int>);
static_assert(first_writable_cell(^^Cell const*, NondetTag::Absent) == std::meta::info{});
static_assert(first_writable_cell(^^HoldsACell const, NondetTag::Absent) == std::meta::info{});

}  // namespace detail::transfer_self_test

}  // namespace foundation::transfer

// Rule 6 outside the base: a class outside foundation and fixy that states
// by_arguments gets no property from the mark, and rule 8 reads its members.
// The member refers to a plain int, which refuses each property.  Owner, the
// twin of the class in the base, holds each property of its argument.
namespace transfer_outside_checks {

namespace transfer = ::foundation::transfer;

template <class T>
struct[[= transfer::by_arguments{}]] OutsideOwner {
    int& unread;
};
static_assert(!transfer::Sendable<OutsideOwner<int>> && !transfer::Shareable<OutsideOwner<int>>);
static_assert(transfer::Sendable<transfer::detail::transfer_self_test::Owner<int>>);

}  // namespace transfer_outside_checks
