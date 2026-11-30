// The compile-time checks of foundation/core/Frame.h.

#include <foundation/core/Frame.h>

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Grow.h>
#include <foundation/core/List.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/core/Verbs.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::frame_checks {

// The brand that a check names.  A program gets each brand from a frame door.
struct CheckBrand final {};

// A body that writes nothing and gives nothing, and a body that gives an
// integer.
struct WritesNothing final {
    template <class Run>
    void operator()(Run /*run*/) const noexcept {}
};
struct CountsElements final {
    template <class Run>
    std::size_t operator()(Run run) const noexcept {
        return run.size();
    }
};

// ── RefMut ────────────────────────────────────────────────────────────

// A RefMut has the size of one pointer.  It does not copy, its move and its
// end are trivial, so the ABI passes it in a register, and its assignment is
// not, so std::bit_cast builds none.  No constructor takes a pointer or an
// object with no key.
static_assert(sizeof(RefMut<int, CheckBrand>) == sizeof(int*));
static_assert(!std::is_copy_constructible_v<RefMut<int, CheckBrand>>);
static_assert(std::is_trivially_move_constructible_v<RefMut<int, CheckBrand>>);
static_assert(std::is_trivially_destructible_v<RefMut<int, CheckBrand>>);
static_assert(!std::is_trivially_copyable_v<RefMut<int, CheckBrand>>);
static_assert(!std::is_copy_assignable_v<RefMut<int, CheckBrand>>);
static_assert(!std::is_default_constructible_v<RefMut<int, CheckBrand>>);
static_assert(!std::is_constructible_v<RefMut<int, CheckBrand>, int*>);
static_assert(!std::is_constructible_v<RefMut<int, CheckBrand>, int&>);
static_assert(std::is_same_v<RefMut<int, CheckBrand>::brand_type, CheckBrand>);

// A RefMut writes its object, so a const, an array, a volatile and a
// reference have none.
static_assert(UniqueTarget<int> && UniqueTarget<FixedArray<int, 2>>);
static_assert(!UniqueTarget<int const> && !UniqueTarget<int[2]> && !UniqueTarget<int volatile>);
static_assert(!UniqueTarget<int&> && !UniqueTarget<void>);

// A const RefMut reads its object, and a RefMut that is not const writes it.
static_assert(std::is_same_v<decltype(*std::declval<RefMut<int, CheckBrand>&>()), int&>);
static_assert(std::is_same_v<decltype(*std::declval<RefMut<int, CheckBrand> const&>()), int const&>);

// The key of the frame doors has no public constructor.
static_assert(!std::is_default_constructible_v<FrameKey>);
static_assert(!std::is_copy_assignable_v<FrameKey>);

// The door of the key is private to the door classes of the owners above
// Frame.h, and the member of each door class is private to its owners.  So
// this unit reaches no key.  A class with a public member of the same shape
// passes, so each requires-expression reads the access and not its shape.  No
// door is an object.
template <class Door>
concept ReachesFrameKey = requires { Door::key(); };
template <class Door>
concept ReachesDoorKey = requires { Door::key_(); };
struct OpenKeyDoor final {
    static constexpr int key() noexcept { return 0; }
    static constexpr int key_() noexcept { return 0; }
};
static_assert(ReachesFrameKey<OpenKeyDoor> && ReachesDoorKey<OpenKeyDoor>);
static_assert(!ReachesFrameKey<FrameDoor>);
static_assert(!ReachesDoorKey<RegionFrameKeyDoor> && !ReachesDoorKey<ArrayFrameKeyDoor>);
static_assert(!ReachesDoorKey<BoxFrameKeyDoor>);
static_assert(!ReachesDoorKey<ChoiceFrameKeyDoor>);
static_assert(!std::is_default_constructible_v<FrameDoor> && !std::is_trivially_copyable_v<FrameDoor>);
static_assert(!std::is_default_constructible_v<RegionFrameKeyDoor>);
static_assert(!std::is_trivially_copyable_v<RegionFrameKeyDoor>);

// ── The result of a frame ─────────────────────────────────────────────

// The result of a body leaves the frame: void and a plain value pass, and a
// reference, an address, a borrow of the frame and a value that names the
// brand of the frame are refused.
template <class Brand>
struct Proof final {};
static_assert(FrameResult<void, CheckBrand> && FrameResult<int, CheckBrand>);
static_assert(FrameResult<Record<int, bool>, CheckBrand> && FrameResult<int const, CheckBrand>);
static_assert(!FrameResult<int&, CheckBrand> && !FrameResult<int*, CheckBrand>);
static_assert(!FrameResult<RefMut<int, CheckBrand>, CheckBrand> && !FrameResult<ViewMut<int, CheckBrand>, CheckBrand>);
static_assert(!FrameResult<Option<Ref<int, CheckBrand>>, CheckBrand> && !FrameResult<View<int>, CheckBrand>);
static_assert(!FrameResult<Proof<CheckBrand>, CheckBrand> && !FrameResult<CheckBrand, CheckBrand>);

// ── The frame door of an owner ────────────────────────────────────────

// The free door gives the owner back for a body that gives void, and a
// Record of the result and the owner for a body that gives a value.
static_assert(std::is_same_v<decltype(with_mut(std::declval<HeapArray<int>>(), CountsElements{})),
                             Record<std::size_t, HeapArray<int>>>);
static_assert(std::is_same_v<decltype(with_mut(std::declval<MaskedArray<int>>(), WritesNothing{})), MaskedArray<int>>);
static_assert(std::is_same_v<decltype(with_mut(std::declval<FixedList<int, 4>>(), CountsElements{})),
                             Record<std::size_t, FixedList<int, 4>>>);

// The free door takes an owner only by move, and only an owner of the
// family: a named owner, a const owner, a View and a text have no frame
// door.  A FixedArray lends in place through its member door, so the free
// door takes it in no form.  The probes are variable templates and not
// concepts, because they gate nothing.
template <class Owner>
constexpr bool frames = requires(Owner&& owner) { with_mut(static_cast<Owner&&>(owner), WritesNothing{}); };
static_assert(frames<HeapArray<int>> && !frames<HeapArray<int>&> && !frames<HeapArray<int> const>);
static_assert(!frames<FixedArray<int, 2>> && !frames<FixedArray<int, 2>&>);
static_assert(!frames<View<int>> && !frames<GrowText> && !frames<HeapText>);

// A body whose result does not leave the frame binds to the deleted twin.
struct GivesRun final {
    template <class Run>
    Run operator()(Run run) const noexcept {
        return run;
    }
};
template <class Owner, class Body>
constexpr bool frames_with = requires(Owner&& owner, Body body) { with_mut(static_cast<Owner&&>(owner), body); };
static_assert(!frames_with<HeapArray<int>, GivesRun> && frames_with<HeapArray<int>, CountsElements>);

// ── The loan key ──────────────────────────────────────────────────────

// A key is empty and linear.  It does not copy, its move and its end are
// trivial, its assignment is not, so std::bit_cast builds none, and only its
// token builds it.
static_assert(std::is_empty_v<LoanKey<CheckBrand>> && ::foundation::linear::is_linear_v<LoanKey<CheckBrand>>);
static_assert(!std::is_copy_constructible_v<LoanKey<CheckBrand>> && !std::is_copy_assignable_v<LoanKey<CheckBrand>>);
static_assert(std::is_trivially_move_constructible_v<LoanKey<CheckBrand>>);
static_assert(std::is_trivially_destructible_v<LoanKey<CheckBrand>>);
static_assert(!std::is_trivially_copyable_v<LoanKey<CheckBrand>>);
static_assert(!std::is_default_constructible_v<LoanKey<CheckBrand>>);
static_assert(std::is_same_v<LoanKey<CheckBrand>::brand_type, CheckBrand>);

// The gate: a key, a reference to it, a class that holds a reference to it
// and a sum that holds it reach a key of the brand.  A key of a second brand,
// a plain value and a keyed array do not.  DefaultBrand and Unkeyed name no
// owner, so they have no gate.  A Ref of a key does not compile at all.
struct OtherBrand final {};
struct KeyReference {
    LoanKey<CheckBrand>& key;
};
static_assert(!ReachesNoLoanKey<LoanKey<CheckBrand>, CheckBrand>);
static_assert(!ReachesNoLoanKey<LoanKey<CheckBrand>&, CheckBrand>);
static_assert(!ReachesNoLoanKey<KeyReference, CheckBrand>);
static_assert(!ReachesNoLoanKey<Option<LoanKey<CheckBrand>>, CheckBrand>);
static_assert(ReachesNoLoanKey<LoanKey<OtherBrand>, CheckBrand> && ReachesNoLoanKey<int, CheckBrand>);
static_assert(ReachesNoLoanKey<FixedArray<int, 4, CheckBrand>, CheckBrand>);
static_assert(!ReachesNoLoanKey<int, ::foundation::brand::DefaultBrand> && !ReachesNoLoanKey<int, Unkeyed>);

// The borrow of a marked class: the walk finds a marked class of the brand
// that a value borrows, and not one that it holds by value.  A marked class
// of another brand is no hit.
struct BorrowsKeyedOwner {
    FixedArray<int, 4, CheckBrand>& owner;
};
struct HoldsKeyedOwner {
    FixedArray<int, 4, CheckBrand> owner;
};
static_assert(reaches_borrowed_key_owner_(^^BorrowsKeyedOwner, ^^CheckBrand));
static_assert(!reaches_borrowed_key_owner_(^^HoldsKeyedOwner, ^^CheckBrand));
static_assert(!reaches_borrowed_key_owner_(^^BorrowsKeyedOwner, ^^OtherBrand));

// A key of a dispatch brand is a loan key as each other key: linear, and it
// moves.  No holder takes a dispatch brand (the dispatch brand).
struct[[= dispatch_brand{}]] CheckDispatchBrand final {};
static_assert(IsDispatchBrand<CheckDispatchBrand> && !IsDispatchBrand<CheckBrand>);
static_assert(::foundation::linear::is_linear_v<LoanKey<CheckDispatchBrand>>);
static_assert(std::is_nothrow_move_constructible_v<LoanKey<CheckDispatchBrand>>);

// A spelling with no key brand is the array of Unkeyed, with no key.  A
// brand of a mint and a named brand are key brands.
static_assert(std::is_same_v<FixedArray<int, 4>, FixedArray<int, 4, Unkeyed>>);
static_assert(IsKeyBrand<CheckBrand> && !IsKeyBrand<Unkeyed> && !IsKeyBrand<::foundation::brand::DefaultBrand>);

// The keyed doors of a FixedArray: the move form gives the key back alone or
// after the result, and the borrow form gives the result.  A keyed array has
// no door with no key, and an array of Unkeyed has no frame door.
using KeyedArray = FixedArray<int, 4, CheckBrand>;
static_assert(
    std::is_same_v<decltype(std::declval<KeyedArray&>().with_mut(std::declval<LoanKey<CheckBrand>>(), WritesNothing{})),
                   LoanKey<CheckBrand>>);
static_assert(std::is_same_v<decltype(std::declval<KeyedArray&>().with_mut(std::declval<LoanKey<CheckBrand>>(),
                                                                           CountsElements{})),
                             Record<std::size_t, LoanKey<CheckBrand>>>);
static_assert(std::is_same_v<decltype(std::declval<KeyedArray&>().with_mut(std::declval<LoanKey<CheckBrand>&>(),
                                                                           CountsElements{})),
                             std::size_t>);
static_assert(
    std::is_same_v<
        decltype(std::declval<KeyedArray&>().with_mut(std::declval<LoanKey<CheckBrand>&>(), WritesNothing{})), void>);
// An array of Unkeyed opens no frame at all.  The last line is the control of
// the test.
struct LendsWithNoKey final {
    template <class Body>
    void with_mut(Body&& body) & noexcept;
};
template <class Array>
constexpr bool opens_with_no_key = requires(Array& array) { array.with_mut(WritesNothing{}); };
static_assert(!opens_with_no_key<KeyedArray> && !opens_with_no_key<FixedArray<int, 4>>);
static_assert(opens_with_no_key<LendsWithNoKey>);
template <class Array>
constexpr bool opens_with_key =
    requires(Array& array, LoanKey<CheckBrand>& key) { array.with_mut(key, WritesNothing{}); };
static_assert(opens_with_key<KeyedArray> && !opens_with_key<FixedArray<int, 4>>);

// ── Erased object ─────────────────────────────────────────────────────

// A class whose own member is a pointer to Target.  The argument gives the
// type of the pointer, so PointsAt<void> holds a pointer to void, and void is
// a type argument that no walk reads.
template <class Target>
struct PointsAt {
    std::add_pointer_t<Target> address{};
};
using HoldsVoid = PointsAt<void>;
struct ReachesVoid {
    HoldsVoid& target;
};
struct DerivesVoid : HoldsVoid {};
// A pointer to void is a hit: alone, behind a pointer, in an array, as a
// member of a class, in a base, and behind a reference member.
static_assert(!ReachesNoErasedObject<void*> && !ReachesNoErasedObject<void const*> && !ReachesNoErasedObject<void**>);
static_assert(!ReachesNoErasedObject<void* [2]> && !ReachesNoErasedObject<HoldsVoid>);
static_assert(!ReachesNoErasedObject<PointsAt<void const>> && !ReachesNoErasedObject<PointsAt<HoldsVoid>>);
static_assert(!ReachesNoErasedObject<FixedArray<void*, 2>> && !ReachesNoErasedObject<HoldsVoid[2]>);
static_assert(!ReachesNoErasedObject<ReachesVoid> && !ReachesNoErasedObject<DerivesVoid>);
static_assert(!ReachesNoErasedObject<HoldsVoid*> && !ReachesNoErasedObject<HoldsVoid const&>);
// A borrow, an owner and a sum of the base give what they hold.
static_assert(!ReachesNoErasedObject<View<void*>> && !ReachesNoErasedObject<View<HoldsVoid>>);
static_assert(!ReachesNoErasedObject<Ref<HoldsVoid, CheckBrand>> && !ReachesNoErasedObject<Box<HoldsVoid>>);
static_assert(!ReachesNoErasedObject<HeapArray<HoldsVoid>> && !ReachesNoErasedObject<FixedArray<HoldsVoid, 2>>);
static_assert(!ReachesNoErasedObject<Option<void*>> && !ReachesNoErasedObject<Option<HoldsVoid>>);
static_assert(!ReachesNoErasedObject<Record<int, HoldsVoid>> && !ReachesNoErasedObject<FixedList<HoldsVoid, 4>>);
// The two classes of the base that give an object back from a pointer to void.
static_assert(!ReachesNoErasedObject<ErasedAddress> && !ReachesNoErasedObject<Option<ErasedAddress>>);
static_assert(!ReachesNoErasedObject<CallRef<void() noexcept>>
              && !ReachesNoErasedObject<CallRef<int(int) noexcept> const&>);
// A type that holds no pointer to void is no hit.  A pointer to a function, a
// function type and a pointer to member name types and hold no object.
struct PlainWords {
    int first = 0;
    long second = 0;
};
template <class Call, class Member, class Words>
struct HoldsCall {
    Call call{};
    Member member{};
    Words words{};
};
using CallsWords = HoldsCall<void (*)(void*) noexcept, int PlainWords::*, PlainWords*>;
static_assert(ReachesNoErasedObject<int> && ReachesNoErasedObject<PlainWords> && ReachesNoErasedObject<PlainWords*>);
static_assert(ReachesNoErasedObject<void (*)(void*) noexcept> && ReachesNoErasedObject<void (&)(void*)>);
static_assert(ReachesNoErasedObject<CallsWords> && ReachesNoErasedObject<CallsWords&>);
static_assert(ReachesNoErasedObject<int PlainWords::*> && ReachesNoErasedObject<PointsAt<PlainWords>>);
static_assert(ReachesNoErasedObject<View<int>> && ReachesNoErasedObject<Ref<PlainWords, CheckBrand>>);
static_assert(ReachesNoErasedObject<HeapArray<CallsWords>> && ReachesNoErasedObject<Option<PlainWords>>);
static_assert(ReachesNoErasedObject<Box<PlainWords>> && ReachesNoErasedObject<LoanKey<CheckBrand>>);
// The answer of a closure is the union of the answers of its captures.
template <class Address>
[[nodiscard]] consteval bool closures_reach_erased_objects() {
    Address address{};
    HoldsVoid holder{};
    PlainWords words{};
    int count = 0;
    auto by_copy = [address]() noexcept { return address == nullptr; };
    auto by_reference = [&address]() noexcept { return address == nullptr; };
    auto through_class = [&holder]() noexcept { return holder.address == nullptr; };
    auto through_closure = [&by_copy]() noexcept { return by_copy(); };
    auto of_words = [&words, count]() noexcept { return words.first + count; };
    auto of_nothing = []() noexcept {};
    return !ReachesNoErasedObject<decltype(by_copy)> && !ReachesNoErasedObject<decltype(by_reference)>
        && !ReachesNoErasedObject<decltype(through_class)> && !ReachesNoErasedObject<decltype(through_closure)>
        && ReachesNoErasedObject<decltype(of_words)> && ReachesNoErasedObject<decltype(of_nothing)>;
}
static_assert(closures_reach_erased_objects<void*>());

// The statement names_data_bytes.  The walk reads the own pointers to void of
// a class of the base with the statement as no hit.  Each other part of the
// class keeps its answer: a member class with a pointer of its own, and an
// array of pointers.
template <class Target>
class[[= names_data_bytes{}]] StatesData {
public:
    [[nodiscard]] bool is_null() const noexcept { return address_ == nullptr; }

private:
    std::add_pointer_t<Target> address_{};
    std::add_pointer_t<Target const> second_{};
};
template <class Target>
class[[= names_data_bytes{}]] StatesOverHolder {
    std::add_pointer_t<Target> address_{};
    PointsAt<Target> inner_{};
};
template <class Target>
class[[= names_data_bytes{}]] StatesOverRow {
    std::add_pointer_t<Target> address_{};
    FixedArray<std::add_pointer_t<Target>, 2> row_{};
};
static_assert(detail::states_data_bytes_v<StatesData<void>>);
static_assert(ReachesNoErasedObject<StatesData<void>> && ReachesNoErasedObject<Option<StatesData<void>>>);
static_assert(ReachesNoErasedObject<HeapArray<StatesData<void>>> && ReachesNoErasedObject<View<StatesData<void>>>);
static_assert(!ReachesNoErasedObject<StatesOverHolder<void>> && !ReachesNoErasedObject<StatesOverRow<void>>);
// The walk does not trust the statement of a class with a public member
// function that can give an object back: a member function template, and a
// member function whose result is a pointer, or a reference to a type other
// than the class.  A private member function is a door of no caller.
template <class Target>
class[[= names_data_bytes{}]] RestoresObject {
public:
    template <class Object>
    [[nodiscard]] Object& restore() const noexcept;

private:
    std::add_pointer_t<Target> address_{};
};
template <class Target>
class[[= names_data_bytes{}]] GivesPointer {
public:
    [[nodiscard]] std::add_pointer_t<Target> first() const noexcept;

private:
    std::add_pointer_t<Target> address_{};
};
template <class Target>
class[[= names_data_bytes{}]] GivesReference {
public:
    [[nodiscard]] PlainWords const& first() const noexcept;

private:
    std::add_pointer_t<Target> address_{};
};
template <class Target>
class[[= names_data_bytes{}]] AssignsItself {
public:
    AssignsItself& operator=(AssignsItself const& other) noexcept;
    template <class Source>
    explicit AssignsItself(Source const& source) noexcept;

private:
    [[nodiscard]] std::add_pointer_t<Target> first_() const noexcept;

    std::add_pointer_t<Target> address_{};
};
static_assert(!detail::states_data_bytes_v<RestoresObject<void>> && !ReachesNoErasedObject<RestoresObject<void>>);
static_assert(!detail::states_data_bytes_v<GivesPointer<void>> && !ReachesNoErasedObject<GivesPointer<void>>);
static_assert(!detail::states_data_bytes_v<GivesReference<void>> && !ReachesNoErasedObject<GivesReference<void>>);
static_assert(detail::states_data_bytes_v<AssignsItself<void>> && ReachesNoErasedObject<AssignsItself<void>>);
static_assert(!detail::states_data_bytes_v<HoldsVoid> && !detail::states_data_bytes_v<PlainWords>);

// ── The closed surface ────────────────────────────────────────────────

// A RefMut gives the dereference and its brand, and no other member.
inline constexpr TextView frame_names{"brand_type"};
CRUCIBLE_CLOSED_SURFACE(frame_names, RefMut<int, CheckBrand>, DereferenceProtocol);

}  // namespace detail::frame_checks

}  // namespace foundation::core

// A class outside the base that states names_data_bytes{} states nothing that
// the walk trusts, so its pointer to void is an erased object.
namespace frame_outside_checks {

template <class Target>
class[[= ::foundation::core::names_data_bytes{}]] StatesOutside {
    std::add_pointer_t<Target> address_{};
};
static_assert(!::foundation::core::detail::states_data_bytes_v<StatesOutside<void>>);
static_assert(!::foundation::core::ReachesNoErasedObject<StatesOutside<void>>);

}  // namespace frame_outside_checks
