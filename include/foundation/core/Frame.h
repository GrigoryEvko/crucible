#pragma once

// The frame of a unique borrow: the key of the frame doors, and RefMut.
//
// A frame door gives a body the unique borrow of what an owner holds, for
// the time of the call.  This is the inout parameter of Hylo, and the split
// of a borrow in the linear design: own -o view (x) (view -o own).  The door
// has three forms.
//
//   with_mut(std::move(owner), body)
//                       of HeapArray and MaskedArray, the owners on the heap,
//                       and of FixedList: the owner moves into the frame of the
//                       door, body gets the ViewMut<T, Brand> of the elements
//                       (foundation/core/Region.h), and the door gives the
//                       owner back.  While the body runs, the caller
//                       holds no name for the owner: the name that the caller
//                       moved from holds no storage, or no element of a
//                       FixedList
//   owner.with_mut(key, body)
//                       of a keyed FixedArray, an inline owner: body gets the
//                       ViewMut<T, Brand> of the elements in place, and the
//                       door gives the result of body.  The door writes no
//                       byte of the owner.  The LoanKey of the owner keeps a
//                       second frame of it out (the loan key)
//   sum.with_mut(arms...)
//                       of Option, Result and OneOf: the arm of the active
//                       alternative gets the RefMut<T, Brand> of its payload
//                       in place, and the sum keeps the payload
//
// Family
//   Each door of the family stands beside its owner.  Each door that lends a
//   ViewMut or a RefMut builds it with the key of this header:
//     with_mut(std::move(owner), body)   HeapArray and MaskedArray
//                       (foundation/core/Array.h) and FixedList (List.h)
//     with_mut(std::move(box), body)   the object of a Box
//                       (foundation/core/Ref.h): the Box moves into the frame
//                       and comes back, with no key
//     array.with_mut(key, body)   a keyed FixedArray (Array.h) or a keyed
//                       FixedHeapArray (FixedHeapArray.h), in place, with its
//                       LoanKey (the loan key), by move or by a borrow of the
//                       key
//     array.with_element(key, index, body)   one element of a keyed
//                       FixedArray or of a keyed FixedHeapArray, with its LoanKey
//     array.with_masked(key, body)   the element at key & (count - 1) of a
//                       MaskedArray (Array.h), given to the body in place, with
//                       no LoanKey: the key is the position
//     with_mut_windows<T>(block, key, windows, body)   some windows of a
//                       KeyedBytes block, with its LoanKey (foundation/AlignedBytes.h)
//     sum.with_mut(arms...)   Option and Result (Choice.h) and OneOf (OneOf.h)
//     array.with_element(index, body)   the element at an Index<N> of a
//                       FixedArray or of a FixedHeapArray with no key, given
//                       to the body in place (Array.h).  The body writes it
//                       only when two threads can write it at the same time
//     array.with_element(position, on_some, on_none)   the element at a
//                       position of a HeapArray (Array.h), given to an arm in
//                       place, with no key
//     with_mut_windows<T>(std::move(block), windows, body)   one ViewMut<T> for
//                       each of some disjoint windows of an AlignedBytes
//                       (foundation/AlignedBytes.h), as slice::get_disjoint_mut
//                       of Rust gives one unique borrow for each of some
//                       indexes.  The block moves into the frame and comes
//                       back, with no key
//     build_fixed_array<T, N>(body)   a new FixedArray (Array.h): the array is a
//                       local of the door while body runs, so no name of it is
//                       in the scope of the caller, and it takes no key
//
// A borrow of a run that other frames of the same storage nest inside, such
// as the records of one op that runs other ops, takes a window door of a
// WindowStack (foundation/core/WindowStack.h): each door lends a window that no
// other open window holds, and the windows end in the reverse order of their
// opens.
//
// A body of the first form that gives void gives the owner back alone.  A
// body that gives a value gives a Record of the value and the owner.  The
// value holds no borrow and names no brand of the frame (FrameResult of
// foundation/core/Choice.h), so no unique borrow leaves its frame through
// the return.  The bodies and the arms of the other two forms give their
// result, under the same rule.
//
// Two forms of an owner
//   A move of an owner on the heap takes a pointer and a count, so its frame
//   holds the owner at the cost of O(1), and the caller holds no name for it.
//   A move of an inline owner copies each of its elements into the frame and
//   back, and the old name keeps a stale copy.  For a large array that is a
//   copy of the whole run for each frame.  So an inline owner lends its run
//   in place, as a sum does.  Its name stays reachable in the body, through a
//   capture, a Ref or a function that the body calls.  So it opens a frame
//   only with the LoanKey of its brand, which the body cannot reach (the loan
//   key), and an inline owner with no key opens none.
//
// Two forms
//   A sum is a small value that its holder keeps, often as a member that
//   other code reads.  A move into a frame would write that member two
//   times, and a read of its state from a second thread would race with the
//   move.  So the door of a sum writes no byte of the sum.  It works as the
//   borrow match does: the rule borrow-match refuses an arm that assigns,
//   moves or changes the sum, and an owning sum counts the lend (the lend
//   count in Choice.h).  A sum gives one object, and no kernel reads two of
//   them, so its frame needs no alias proof.
//
//   An owner gives a run, and a door of a kernel reads the brands of runs to
//   prove that they do not overlap (the alias proof).  That proof needs a
//   frame that holds its owner, so the door of a heap owner takes the owner
//   by move, and the door of an inline owner lends in place with the key of
//   the owner (the two forms of an owner).
//
// Brand of a frame
//   Each frame door takes a scope brand (CRUCIBLE_SCOPE_BRAND of
//   foundation/Brand.h) in its last template parameter, after a pack that
//   takes each explicit argument, so no caller names it.  Each unique borrow
//   that the frame gives carries that brand.  Only a frame door makes the key
//   of the constructors of ViewMut and RefMut, so each unique borrow comes
//   from a frame.  Each call site of a door gives its frame a brand of its
//   own.  The door of a heap owner is a function at namespace scope.  The
//   door of an inline owner and the door of a sum are member templates, and
//   GCC 16 gives their default lambda a type for each call site too, as two
//   nested frames of one Option type show.  No proof reads the brand of a
//   frame of a sum.  The brand keeps the RefMut out
//   of the result of the arm, and the rule brand-escape keeps it out of each
//   object of static or thread storage duration.
//
// Alias proof
//   A frame of a heap owner holds its owner by value, and a frame of an inline
//   owner holds the one key of its brand, so no two live frames hold one
//   object.  A second key of the brand from a second run of its mint call is
//   the one route past this for a keyed owner of the class form (the brand of
//   a key), and a holder Keyed closes it.  An owner owns its storage alone, so the runs of two frames do not
//   overlap.  Thus two ViewMuts of two different brands name storage that does
//   not overlap.  A call site that runs two times, in a loop or in
//   a recursion, gives its two frames one brand.  One brand proves no
//   difference, so a reader of the brands takes the slow and safe path for
//   it.  The proof needs a brand for each frame, and not a brand for each
//   run of a site.
//
//   A plain View that the caller made before the frame can still name the
//   storage of a heap owner.  A View has no brand, so it proves no
//   difference either.
//
//   A door can lend the run of a ViewMut again with a brand of its own, as the
//   region scope door does.  The ViewMut moves into the frame of that door, and
//   the move leaves no run under its old name (the unique view of
//   foundation/core/Region.h).  So one run has one brand at a time, also for a
//   second name of the ViewMut that the rule use-after-move does not see.
//
//   A body keeps no borrow of its frame after the frame.  The store check of
//   the door (StoresNoBorrowOutside of foundation/core/CaptureStore.h) refuses a
//   body that can write a borrow into an object that it reaches through a
//   capture, whatever the type of that borrow.  The result of the body holds no
//   borrow.  What stays open: a body can store an address in a type that is no
//   borrow, such as an integer, and it can store a plain View in an object of
//   static or thread storage duration, which no capture names.
//
// A RefMut holds one address.  It does not copy.  A move leaves the source
// with its address, and the rule use-after-move refuses a later use of the
// source.  That rule does not see each second name of a moved RefMut, so no
// door trusts the brand of a RefMut as the proof that two objects differ.  A
// door that would trust it needs the emptied source of a ViewMut first.  The
// move constructor and the destructor are trivial, so the ABI passes a RefMut
// in a register.  The seal makes the move assignment user-provided, so
// std::bit_cast builds no RefMut.
//
// Loan key
//   An owner that lends its run in place stays reachable in the body of its
//   frame: through a capture, a function that the body calls, or a Ref of the
//   owner.  Each door call gives its frame a brand of its own, so a second
//   frame of the same owner would give a second ViewMut of a different brand
//   over the same run, and the alias proof would be false.  So a keyed owner
//   opens a frame only with a LoanKey<Brand> of its own brand:
//     auto [array, key] = mint_keyed_owner(fixed_array_owner<int, 64>);
//     key = array.with_mut(std::move(key), body);   the key moves into the
//                       door, and the door gives it back after the body
//     array.with_mut(key, body);                     the door borrows the key
//                       for the call
//   A key is a linear class with no state.  Only the mint of a keyed owner
//   (mint_keyed_owner of foundation/core/KeyedMint.h) or a root door makes
//   one, with the key of the frame doors that the door class of its header
//   gives (the doors of the owners above this header), so no body makes a
//   key.  A spelling with no key brand, such as FixedArray<T, N>, has the
//   brand Unkeyed and the doors with no key.  A FixedArray and a
//   FixedHeapArray of Unkeyed have the value doors and no frame door.
//
// Gate
//   A keyed door refuses a body that reaches a key of the brand of its owner
//   (ReachesNoLoanKey): a capture of the key, a capture of an object that holds
//   the key or that points to it, at each depth of the walk of
//   foundation/core/KeyWalk.h.  The walk instantiates each class that it
//   reaches through a pointer, and it refuses a class whose members it cannot
//   read, such as an incomplete class behind a pointer.  So a body reaches no
//   key, and a function that the body calls gets only what the body gives it.
//   No code inside the body thus opens a second frame of an owner of the brand
//   with a key of the caller.  A function that mints a key of the same brand
//   again is a second route, which the gate of a keyed owner of the class form
//   does not close (the brand of a key).  A value behind type erasure hides
//   its type from the walk (the erased object).
//
// Erased object
//   A pointer to void names no class.  An ErasedAddress and a CallRef of
//   foundation/core/CallRef.h hold one, and they give the object behind it
//   back with no cast: restore<T>() gives it as a typed object, and the call of
//   a CallRef runs it.  The walk of the gate reads nothing behind such a
//   pointer.  So a body that captures one can reach the owner of its frame, and
//   so can a body whose door lends it one as the element of the owner.  A door
//   of a keyed holder (foundation/core/Keyed.h) thus refuses a body, and
//   a holder refuses an element, that reaches a pointer to void at a depth
//   (ReachesNoErasedObject).  The walk is fail-closed: each pointer to void
//   refuses, also in a class of the base.
//
//   A class of the base whose own pointer to void names bytes of data, and no
//   object of the program, states names_data_bytes{}, as a RunAddress of
//   foundation/core/DataAddress.h does.  The walk reads the own pointers of
//   such a class as no erased object.  It trusts the statement only on a class
//   of the base with no public member function that can give an object back.
//
//   A pointer to a function and a pointer to member are no erased object.  A
//   function type names each type that the function takes, and a function
//   holds no object.  A pointer to bytes and an address in an integer are
//   outside this rule.
//
// Brand of a key
//   A mint gives the fresh brand of its call site (CRUCIBLE_FRESH_BRAND), so
//   the brand names one mint call and not one object.  Two objects of one
//   brand come from two runs of the call or from a copy of an owner, and one
//   key of the brand opens either one.  The gate keeps each key of the brand
//   out of a body.  It does not keep the owner out: a keyed owner of the class
//   form, such as a keyed FixedArray, is no key, so a body can capture it.  A
//   function that the body calls can run the same mint call again, and that
//   run gives a second key of the brand: a mint call that depends on no
//   template parameter gives one brand to each instance of a function
//   template.  With the owner from the body and that key, the function opens
//   a second frame of the owner while the first frame is open.  No type and no
//   rule refuses this shape for a keyed owner of the class form, so the frames
//   of such an owner do not always open one at a time.  A holder Keyed of
//   foundation/core/Keyed.h holds its key as a member, so its gate refuses a
//   body that reaches the holder, and the shape does not compile.  The rule
//   brand-escape keeps a fresh brand out of a result, a member and an object
//   of static storage duration.  So a key of a fresh brand lives in the
//   automatic storage of the scope of its mint.  A move or a copy of an owner
//   keeps its brand, because the brand is in its type.
//
// Borrow of a root door
//   A key of a named brand has three sources.  A root door, which starts a
//   thread or is the door of one dispatch, mints a key for each brand that its
//   body names in a trailing parameter LoanKey<B>&.  mint_held_key of
//   foundation/core/KeyedMint.h gives a key of a held brand for the proof that
//   only the holder of the brand builds.  A holder Keyed of
//   foundation/core/Keyed.h mints the one key of a private brand of its own,
//   which no code outside the holder names, so no root door gives a key of it.
//   Another thread, or the caller of a root door in a frame of its own, can
//   hold a key of the brand that the door mints.  So the
//   door refuses a body that reaches an owner of the brand through a borrow:
//   the two keys would open two frames of one owner.  It also refuses a body
//   that reaches a key of the brand in either region, because a body could
//   move its key into a field that the caller reads after the call.  An owner
//   that moves into the body by value stays admitted (BorrowsNoKeyOwner).
//   A key brand that opens one side of an owner of another brand states that
//   brand: it derives from states_owner_brand<OwnerBrand>.  The walk then
//   counts an owner of the stated brand as an owner of the key brand, so a
//   body that borrows the owner and names a key of one of its sides gets no
//   second key of that side.  A statement only makes the walk refuse more
//   bodies, so a brand that states a brand it does not open weakens no proof.
//
// Dispatch brand
//   The body of a dispatch reaches its owners through outside data, such as the
//   Vigil of the PyTorch boundary, so the borrow walk does not apply to it.  A
//   brand of such an owner states dispatch_brand{}.  Only the dispatch door of
//   fixy/concurrent/Dispatch.h mints a key of it, one window at a time on each
//   thread, and each door that starts a thread refuses it
//   (foundation/core/RootKeys.h).  A key of a dispatch brand does not move, so
//   no body moves it into a field that outlives the window.  Ref, Box, View,
//   ViewMut and RefMut refuse a key of each brand as their element, so no body
//   keeps a borrow of it either.  The quarantine refuses a raw pointer outside
//   the base.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/KeyWalk.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <meta>
#include <type_traits>

namespace foundation::core {

// Doors of the owners above this header
// An owner in a header above this one builds a ViewMut, a RefMut or a
// LoanKey of what it holds, or reads the run of an owner that it holds with
// the key of a frame, such as frame_run_ of a FixedArray.  An invariant of
// the owner proves the run and the brand: the frame of a door holds its
// owner, a mint gives the fresh brand of its call, or the owner reads only an
// array of its own.  Such an owner reaches the key through one plain door
// class.  This header declares the class, and detail::FrameDoor names it as
// a friend.  The header of the owner defines it, and the owner is its friend.
// The comment of each door states the invariant of its owners.  A home owner
// row of utils/rule-table.txt keeps the one definition of each door in that
// header, so no other file defines a second door of the same name.
class RegionFrameKeyDoor;
class ArrayFrameKeyDoor;
class FixedHeapArrayFrameKeyDoor;
class BoxFrameKeyDoor;
class ChoiceFrameKeyDoor;
class OneOfFrameKeyDoor;
class WindowLoanFrameKeyDoor;
class SortFrameKeyDoor;
class ReduceFrameKeyDoor;
class ProtocolFrameKeyDoor;
class AlignedBytesFrameKeyDoor;
class OwnedRegionFrameKeyDoor;
class CyclicBufferFrameKeyDoor;
class KeyedMintFrameKeyDoor;
class ThreadTasksFrameKeyDoor;
class StageFrameKeyDoor;
class DispatchFrameKeyDoor;
class ParallelForFrameKeyDoor;
class LaneRingFrameKeyDoor;
class ArenaFrameDoor;

namespace detail {

// The key of the constructors of ViewMut and RefMut, of a LoanKey, and of the
// frame reads of an owner, such as frame_run_.  FrameDoor is its one friend.
// The door and the key hold no template, so no explicit specialization of a
// template reaches the key.
class FrameDoor;

class [[nodiscard]] FrameKey final {
    friend class FrameDoor;

    constexpr FrameKey() noexcept {}
    constexpr FrameKey(FrameKey const&) noexcept {}

public:
    FrameKey& operator=(FrameKey const&) = delete("a key of a frame door lives for one construction");
};

// The door of the key of the frame doors.  Its one member is private, and
// its friends are the door classes that this header declares (the doors of
// the owners above this header).  So no other code of the base
// builds a ViewMut or a RefMut of a brand that it names over a run or an
// object that it names, and no other code mints a LoanKey.  A helper that
// builds a unique borrow for an owner, such as give_run_back_ of
// foundation/core/Region.h, takes the key from its caller as its proof.
class FrameDoor final : ::foundation::NoObject<FrameDoor> {
    friend class ::foundation::core::RegionFrameKeyDoor;
    friend class ::foundation::core::ArrayFrameKeyDoor;
    friend class ::foundation::core::FixedHeapArrayFrameKeyDoor;
    friend class ::foundation::core::BoxFrameKeyDoor;
    friend class ::foundation::core::ChoiceFrameKeyDoor;
    friend class ::foundation::core::OneOfFrameKeyDoor;
    friend class ::foundation::core::WindowLoanFrameKeyDoor;
    friend class ::foundation::core::SortFrameKeyDoor;
    friend class ::foundation::core::ReduceFrameKeyDoor;
    friend class ::foundation::core::ProtocolFrameKeyDoor;
    friend class ::foundation::core::AlignedBytesFrameKeyDoor;
    friend class ::foundation::core::OwnedRegionFrameKeyDoor;
    friend class ::foundation::core::CyclicBufferFrameKeyDoor;
    friend class ::foundation::core::KeyedMintFrameKeyDoor;
    friend class ::foundation::core::ThreadTasksFrameKeyDoor;
    friend class ::foundation::core::StageFrameKeyDoor;
    friend class ::foundation::core::DispatchFrameKeyDoor;
    friend class ::foundation::core::ParallelForFrameKeyDoor;
    friend class ::foundation::core::LaneRingFrameKeyDoor;
    friend class ::foundation::core::ArenaFrameDoor;

    [[nodiscard]] CRUCIBLE_INLINE static constexpr FrameKey key() noexcept { return FrameKey{}; }
};

// The type that the call static_cast<Body&&>(body)(argument) of a door gives
// for an argument of type Argument.  Each door calls its body with the call
// operator, so the alias reads that call alone.  It instantiates none of the
// classes of std::invoke_result, which the body of each call of a door would
// instantiate again.
template <class Body, class Argument>
using body_result_t = decltype(::std::declval<Body>()(::std::declval<Argument>()));

// True when type is a scope brand or names one: the closure type of
// CRUCIBLE_SCOPE_BRAND, whose call operator holds the mark
// foundation::brand::scope_brand, or a class template specialization with
// such a type argument at each depth, such as the brand of a view of a walk
// of rows.  A value of a scope brand does not outlive the call of its mint
// (foundation/Brand.h).  The call operator of a closure is public, so the
// current access context reads it.  Each loop reads its list one time, so a
// class with many template arguments, such as an index sequence of 256
// positions, costs one read of the list.  Complexity: linear in the members
// of the type, and linear in the type arguments at each depth.  An
// incomplete class, such as a tag that a unit only declares, is no brand.
[[nodiscard]] consteval bool names_scope_brand(std::meta::info type) {
    if (!std::meta::is_class_type(type) || !std::meta::is_complete_type(type)) return false;
    std::vector<std::meta::info> const members = std::meta::members_of(type, std::meta::access_context::current());
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const member = members[index];
        if (std::meta::is_function(member) && std::meta::is_operator_function(member)
            && std::meta::operator_of(member) == std::meta::operators::op_parentheses
            && !std::meta::annotations_of_with_type(member, ^^::foundation::brand::scope_brand).empty()) {
            return true;
        }
    }
    if (!std::meta::has_template_arguments(type)) return false;
    std::vector<std::meta::info> const arguments = std::meta::template_arguments_of(type);
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        if (std::meta::is_type(arguments[index]) && names_scope_brand(std::meta::dealias(arguments[index])))
            return true;
    }
    return false;
}

}  // namespace detail

// The object of a unique borrow: an object type that is not an array, not
// const and not volatile.  A unique borrow writes its object, so a const
// object has none.
template <class T>
concept UniqueTarget = std::is_object_v<T> && !std::is_array_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>;

// The unique borrow of one object that a frame door holds, such as the
// payload of a sum.  The brand is the brand of the frame.  No door trusts it as
// the proof that two objects differ, because a move leaves the source with its
// address (the head of this header).
template <class T, ::foundation::brand::IsBrand Brand>
    requires UniqueTarget<T>
class [[nodiscard]] RefMut final {
    static_assert(!detail::is_loan_key_type_(^^T),
                  "a RefMut of a LoanKey would keep a borrow of the key past the frame that lent it: borrow the key "
                  "with LoanKey<B>& for the call");

    T* object_ = nullptr;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    using brand_type = Brand;

    // The borrow of object, with the key that only FrameDoor builds.  A
    // reference is never null, so no key makes a null RefMut.
    constexpr RefMut(detail::FrameKey const& /*key*/, T& object) noexcept : object_{__builtin_addressof(object)} {}

    RefMut(RefMut const&) = delete("a RefMut is the one writer of its object: a copy would be a second writer");
    RefMut&
    operator=(RefMut const&) = delete("a RefMut is the one writer of its object: a copy would be a second writer");
    constexpr RefMut(RefMut&&) noexcept = default;
    constexpr RefMut& operator=(RefMut&&) noexcept = default;
    ~RefMut() = default;

    [[nodiscard]] constexpr T& operator*() & noexcept { return *object_; }
    [[nodiscard]] constexpr T const& operator*() const& noexcept { return *object_; }
    [[nodiscard]] constexpr T* operator->() & noexcept { return object_; }
    [[nodiscard]] constexpr T const* operator->() const& noexcept { return object_; }
};

// The brand of an owner with no key.  FixedArray<T, N> takes it by default,
// and its frame doors take no key.  No mint and no root door gives a
// LoanKey<Unkeyed>.  The class is a named empty class, so the rule
// brand-escape reads no fresh brand in it, and a spelling of FixedArray<T, N>
// is no site of the rule erased-brand.
struct Unkeyed final {};

// A brand whose owners open their frames only with a LoanKey of it: the
// fresh brand of a mint, or a named brand that a root door gives.  The erased
// identity DefaultBrand and Unkeyed name no owner.
template <class Brand>
concept IsKeyBrand = ::foundation::brand::IsFreshBrand<Brand> && !std::is_same_v<Brand, Unkeyed>;

// The annotation of a dispatch brand (the dispatch brand): a named brand whose
// keys only the dispatch door of fixy/concurrent/Dispatch.h mints.
struct dispatch_brand final {};

// True when the brand states dispatch_brand.  A brand that is not complete
// states nothing.
[[nodiscard]] consteval bool is_dispatch_brand_(std::meta::info brand) {
    std::meta::info const bare = std::meta::dealias(brand);
    return std::meta::is_class_type(bare) && std::meta::is_complete_type(bare)
        && ::foundation::reflect::carries_annotation(bare, ^^dispatch_brand);
}

template <class Brand>
concept IsDispatchBrand = IsKeyBrand<Brand> && is_dispatch_brand_(^^Brand);

// The statement of a key brand that opens one side of the owners of
// OwnerBrand (the borrow of a root door): the key brand derives from it.  The
// statement is a base and not a member alias, because GCC 16 lists no member
// alias of a specialization whose argument is a fresh brand, and it lists each
// base.  The class is empty, so a brand that derives from it stays empty.
template <class OwnerBrand>
struct states_owner_brand {};

// The key of the frames of the keyed owners of one brand (the loan key).  The
// class is empty, so it costs no byte and no instruction.  It is linear: each
// path gives it back to its holder or ends it through a door.  It does not
// copy, so one key gives one frame at a time.  Its move and its end are
// trivial, and the seal makes its assignment user-provided, so std::bit_cast
// builds no key.  It moves to another thread, and two threads never read one
// key (not_shareable of foundation/Transfer.h).  A key holds no resource, so
// the end of its scope is its door (scope_end_door of foundation/Linear.h).
// DefaultBrand and Unkeyed name no owner, so no mint and no root door gives a
// key of them.  The signature of a keyed door of an owner of Unkeyed names
// the type, and the keyed doors of such an owner take no key, so the class
// takes each brand.
//
// A key of a dispatch brand does not move (the dispatch brand): the key cell
// of the dispatch door builds it in place, and a body borrows it.  So no body
// moves it into a field that outlives the window of its dispatch.  It is no
// linear class then, because the linear shape asks a move.  Its move
// assignment stays, and the seal makes it user-provided, so std::bit_cast
// builds no such key.  Only a second key of the brand could be its source, and
// a window holds one.
template <class Brand>
class [[nodiscard]][[= ::foundation::linear::linear_when<!is_dispatch_brand_(^^Brand)>]]
                   [[= ::foundation::linear::scope_end_door{}]][[= ::foundation::transfer::not_shareable{}]]
                   [[= loan_key_mark{}]][[= detail::loan_key_class_{}]] LoanKey final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    using brand_type = Brand;

    // The key of a mint or of a root door, with the key of the frame doors
    // that only FrameDoor builds.  Only the mints of a keyed owner and the
    // root doors build a loan key.
    constexpr explicit LoanKey(detail::FrameKey const& /*key*/) noexcept {}

    LoanKey(LoanKey const&) =
        delete("a loan key opens one frame at a time: a copy would open a second frame of an owner");
    LoanKey& operator=(LoanKey const&) =
        delete("a loan key opens one frame at a time: a copy would open a second frame of an owner");
    constexpr LoanKey(LoanKey&&) noexcept
        requires(!is_dispatch_brand_(^^Brand))
    = default;
    LoanKey(LoanKey&&)
        requires(is_dispatch_brand_(^^Brand))
    = delete("a key of a dispatch brand stays in the window of its dispatch: a move would carry it past the window");
    constexpr LoanKey& operator=(LoanKey&&) noexcept = default;
    ~LoanKey() = default;
};

namespace detail {

// True when the walk of the gate (the gate) reaches the key from the type root,
// or a class whose members it cannot read: a class that is incomplete in the
// unit, or a class whose state reflection does not show.  Such a class can hold
// the key, so the gate fails closed.  A key with no mark is one that the walk
// does not name, so the answer for it is true too.  Complexity: a read of the
// kept answer of the root (foundation/core/KeyWalk.h), and linear in the marked
// classes that the root reaches.
[[nodiscard]] consteval bool reaches_loan_key_(std::meta::info root, std::meta::info key) {
    if (!is_marked_key_(key)) return true;
    std::meta::info const bare = ::foundation::reflect::bare_type(root);
    if (is_key_free_(bare)) return false;
    KeyReach const& reach = std::meta::extract<KeyReach const&>(kept_key_reach_of(bare));
    return reach.is_refused || reach.holds(key);
}

// The predicate "the key brand states the brand of its owners" (the borrow of a
// root door), on the walk engine of foundation/core/TypeWalk.h.  The walk reads
// the one node of the brand.  A base states_owner_brand<OwnerBrand> of a
// complete class is a hit, and the result is its argument, bare.  The first
// such base wins.  A member states nothing, and neither does a class that is
// not complete.  The result of a brand that states nothing is the brand, which
// the caller gives as owner.  A key brand is an empty class (IsBrand of
// foundation/Brand.h): it has no reference member and shows its state, so the
// door of the engine reads its parts with no instantiation and no refusal.
struct StatesOwnerBrand {
    std::meta::info owner{};

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) {
        namespace refl = ::foundation::reflect;
        if (!std::meta::is_class_type(node.type) || !node.may_read) return false;
        for (refl::TypeNode const& part : walk.direct_parts(node)) {
            bool const is_statement = part.member == std::meta::info{} && std::meta::has_template_arguments(part.type)
                                   && std::meta::template_of(part.type) == ^^states_owner_brand;
            if (!is_statement) continue;
            refl::TypeNodeList const arguments = refl::argument_components_of(part);
            if (arguments.size() == 1) {
                owner = arguments.begin()[0].type;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] consteval std::meta::info result(bool /*is_found*/) const { return owner; }
};

// The brand of the owners that a key brand opens (the borrow of a root door):
// the argument of the base states_owner_brand of the key brand, or the key
// brand itself when it states none.  A brand that is not complete states
// nothing.  It is a function that is no template, so no unit can specialize
// what it gives.  Complexity: linear in the bases of the brand, at compile
// time only.
[[nodiscard]] consteval std::meta::info stated_owner_brand_(std::meta::info brand) {
    namespace refl = ::foundation::reflect;
    std::meta::info const bare = refl::bare_type(brand);
    if (!std::meta::is_class_type(bare) || !std::meta::is_complete_type(bare)) {
        return bare;
    }
    for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{bare, true})) {
        bool const is_statement = part.member == std::meta::info{} && std::meta::has_template_arguments(part.type)
                               && std::meta::template_of(part.type) == ^^states_owner_brand;
        if (is_statement) {
            refl::TypeNodeList const arguments = refl::argument_components_of(part);
            if (arguments.size() == 1) {
                return arguments.begin()[0].type;
            }
        }
    }
    return bare;
}

// True for a keyed owner of the brand or a key of the brand: a complete class
// with loan_key_mark whose template arguments name the brand, or the brand
// of its owners that the brand states (stated_owner_brand_).
[[nodiscard]] consteval bool is_owner_or_key_of_(std::meta::info type, std::meta::info brand,
                                                 std::meta::info owner_brand) {
    if (!std::meta::is_class_type(type) || !std::meta::is_complete_type(type)) {
        return false;
    }
    if (!::foundation::reflect::carries_annotation(type, ^^loan_key_mark) || !std::meta::has_template_arguments(type)) {
        return false;
    }
    ::foundation::reflect::TypeNode const node{type, false};
    for (::foundation::reflect::TypeNode const& argument : ::foundation::reflect::argument_components_of(node)) {
        if (!argument.is_value_argument && (argument.type == brand || argument.type == owner_brand)) {
            return true;
        }
    }
    return false;
}

// True when the walk of the borrow of a root door reaches an owner of the
// brand or a key of the brand through a borrow (is_owner_or_key_of_, with
// the brand of the owners that the brand states), or a class whose members it
// cannot read.  walk_owners_ of foundation/core/KeyWalk.h gives the regions of
// the walk, and the root is held.  Complexity: a read of the kept answer of the
// root, and linear in the marked classes that the root reaches through a
// borrow, times their template arguments.
[[nodiscard]] consteval bool reaches_borrowed_key_owner_(std::meta::info root, std::meta::info brand) {
    std::meta::info const bare = ::foundation::reflect::bare_type(root);
    if (is_owner_free_(bare, BorrowRegion::held)) return false;
    KeyReach const& reach = std::meta::extract<KeyReach const&>(kept_owner_reach_of(bare, BorrowRegion::held));
    if (reach.is_refused) return true;
    std::meta::info const owner_brand = stated_owner_brand_(brand);
    for (std::size_t index = 0; index < reach.size; ++index) {
        if (is_owner_or_key_of_(reach.types[index], brand, owner_brand)) return true;
    }
    return false;
}

}  // namespace detail

// True when no value of Root reaches a key of the brand (the gate): no part
// of it, by value, through a reference, a pointer or a template argument, at
// each depth, is a LoanKey<Brand>.  Each keyed door asks it of its body and of
// the element of its owner.  The walk reads each class one time.  Complexity:
// linear in the distinct types that Root reaches, at compile time only.
template <class Root, class Brand>
concept ReachesNoLoanKey =
    IsKeyBrand<Brand> && !detail::reaches_loan_key_(^^std::remove_cvref_t<Root>, std::meta::dealias(^^LoanKey<Brand>));

// True when a part of a body of a root door is safe for a key of the brand
// (the borrow of a root door): it reaches no key of the brand in either region,
// and it reaches no owner of the brand through a borrow.  A root door asks it
// of its body, of the result of the body and of each parameter that is no key.
// Complexity: two walks, linear in the distinct types that Root reaches, at
// compile time only.
template <class Root, class Brand>
concept BorrowsNoKeyOwner =
    ReachesNoLoanKey<Root, Brand>
    && !detail::reaches_borrowed_key_owner_(^^std::remove_cvref_t<Root>, std::meta::dealias(^^Brand));

// The statement of a class of the base whose own pointers to void name bytes
// of data, such as the run of a tensor, and no object of the program (the
// erased object).  No door of the class gives an object back from such a
// pointer.  The walk of an erased object trusts the statement only on a class
// of the base with no public member function that can give an object back
// (states_data_bytes_).  The check file of the header of the class pins the
// statement, and that no friend of the class gives an object back.
struct names_data_bytes final {};

namespace detail {

// True when a public member function of the class can give an object back: a
// member function template that is no constructor, or a member function whose
// result is a pointer, or a reference to a type other than the class.  The
// read takes the public members alone.  A friend is no member, so the check
// file of the class answers for each friend.  Complexity: linear in the
// members of the class, at compile time only.
[[nodiscard]] consteval bool gives_object_back_(std::meta::info type) {
    std::vector<std::meta::info> const members = std::meta::members_of(type, std::meta::access_context::unprivileged());
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const member = members[index];
        if (std::meta::is_constructor_template(member)) continue;
        if (std::meta::is_function_template(member)) return true;
        if (!std::meta::is_function(member) || std::meta::is_constructor(member) || std::meta::is_destructor(member)) {
            continue;
        }
        std::meta::info const result = std::meta::dealias(std::meta::return_type_of(member));
        if (std::meta::is_pointer_type(result)) return true;
        if (std::meta::is_reference_type(result) && ::foundation::reflect::bare_type(result) != type) return true;
    }
    return false;
}

// True for a class that states names_data_bytes{}, when the walk trusts the
// statement: the class is a class of the base, and no public member function
// of it can give an object back.
[[nodiscard]] consteval bool states_data_bytes_(std::meta::info type) {
    return ::foundation::reflect::carries_annotation(type, ^^names_data_bytes)
        && ::foundation::reflect::is_class_of_the_base_(type) && !gives_object_back_(type);
}

// The kept answer of states_data_bytes_ for one class.
template <class Class>
inline constexpr bool states_data_bytes_v = states_data_bytes_(^^Class);

// The class that a pointer to a class with a trusted statement converts to,
// and a pointer to no other class.
struct DataBytesTest final {
    template <class Class>
        requires(states_data_bytes_v<Class>)
    consteval DataBytesTest(Class*) noexcept {}
};

// The predicate "a value of the root reaches an erased object" (the erased
// object), on the walk engine of foundation/core/TypeWalk.h.  A hit is a
// pointer to void.
//
// What a node lists
//   - A pointer gives its target, and an array its element.  A pointer to a
//     function, a function type and a pointer to member give nothing: they
//     name types and hold no object.
//   - A class or a union gives each base and each member, also the ones that
//     the kept parts of a borrow and of an owner hide, so the walk reads the
//     target of the pointer of a View and the elements of a HeapArray.  A
//     member by reference gives its referent.
//   - A class that is not plain gives each type argument too, as the walk of
//     the keys does (foundation/core/KeyWalk.h): such a class can hold a value
//     of an argument in bytes of its own, with no member of that type.
//   - A plain class holds no pointer to an object at any depth
//     (foundation/core/TypeParts.h), so it is free with no walk.
//   - A pointer to void that a class holds as its own member is a hit, unless
//     the class states names_data_bytes{} and the walk trusts the statement.
//     The statement speaks for a member that is a pointer, and for no array of
//     pointers.  The class of a closure states nothing.
//
// A class that the walk cannot read stops the build at the door of the engine.
// A door asks this predicate after the gate of the keys, which refuses each
// such class first.
struct ReachesErasedObject {
    static constexpr WalkRegion reached = WalkRegion::first;

    [[nodiscard]] static consteval bool is_void_pointer_(std::meta::info type) {
        return std::meta::is_pointer_type(type) && std::meta::is_void_type(std::meta::remove_pointer(type));
    }

    [[nodiscard]] static consteval bool is_plain_node_(WalkNode const& node) {
        return is_class_or_union_(node.type) && node.may_read && !is_closure_class_(node.type)
            && is_plain_class_(node.type);
    }

    [[nodiscard]] consteval bool is_free(WalkNode const& node) const { return is_plain_node_(node); }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = node.type;
        if (std::meta::is_pointer_type(type)) {
            std::meta::info const target = std::meta::remove_pointer(type);
            if (std::meta::is_void_type(target)) return true;
            if (!std::meta::is_function_type(target)) walk.push_reached(target, reached);
            return false;
        }
        if (std::meta::is_array_type(type)) {
            walk.push_reached(std::meta::remove_all_extents(type), reached);
            return false;
        }
        if (!is_class_or_union_(type) || is_plain_node_(node)) return false;
        bool const is_closure = is_closure_class_(type);
        if (!is_closure) {
            TypeParts const parts = walk.open(node);
            if (walk.is_stopped()) return true;
            PartRun const run = parts.run();
            for (std::size_t index = 0; index < parts.argument_count; ++index) {
                TypePart const part = run[index];
                if (!std::meta::is_function_type(part.type)) walk.push_reached(part.type, reached);
            }
        }
        HeldRun const held = walk.held_parts(node);
        if (walk.is_stopped()) return true;
        bool has_own_pointer = false;
        for (std::size_t index = 0; index < held.size(); ++index) {
            TypePart const part = held[index];
            if (part.has(PartFact::was_reference)) {
                walk.push_reached(part.type, reached);
                continue;
            }
            if (is_void_pointer_(part.type)) {
                has_own_pointer = true;
            } else {
                walk.push_held(part, reached);
            }
        }
        if (!has_own_pointer) return false;
        return is_closure || !std::meta::is_convertible_type(std::meta::add_pointer(type), ^^DataBytesTest);
    }
};

}  // namespace detail

// True when no value of Root reaches an erased object (the erased object): no
// part of it, by value, through a reference, a pointer, a borrow or a type
// argument, at each depth, is a pointer to void, apart from the own pointers
// of a class of the base that states names_data_bytes{}.  A door of a keyed
// holder asks it of its body after the gate of the keys, and a keyed holder
// asks it of its element.  The concept takes the type alone, so the compiler
// keeps one answer for each body type.  The answer of a closure is the union
// of the kept answers of its captures, and each other root has one kept answer
// in a unit.  Complexity: linear in the distinct types that Root reaches, at
// compile time only.
template <class Root>
concept ReachesNoErasedObject = detail::is_clear_named_root_<detail::ReachesErasedObject>(
    ^^std::remove_cvref_t<Root>, detail::ReachesErasedObject::reached);

}  // namespace foundation::core
