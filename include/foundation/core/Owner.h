#pragma once

// The core of each owner of heap storage in the base: Box, Hole, HeapArray,
// MaskedArray, SegmentList, GrowText, AlignedBytes and SwissTableBuffer.
//
// An owner keeps its fields in a state: a plain record, such as the first
// element and the count.  The state type gives
//
//   emptied(state)   the state of a source after a move.  It owns nothing,
//                    and a growable owner keeps its maximum in it
//
// and one of two forms of its end:
//
//   using facts      the facts of its storage.  The state then shows its blocks
//                    and gives none back: OwnerBlocks of
//                    foundation/core/Storage.h ends its elements and gives its
//                    blocks back (the blocks of an owner there)
//   release(state)   ends what the state owns, for a state that names no facts.
//                    It does nothing for an emptied state.  A state with no
//                    storage of the heap, such as a mapping, also names
//                    NoHeapStorage as its facts
//
// OwnerCore<State, Owner> holds the state and gives the two moves and the end
// of the owner.  An owner derives from the core with itself as Owner, reads
// its fields through state_, and defaults its own moves, so each owner has
// one order.  No member of the core is public, so the public base gives a
// caller no door, and the walks of the roster see the base with no unchecked
// access.
//
// Owner of a core
// The core names its Owner as its one friend.  The constructors, the moves,
// the end and run_key_() are private, so only the Owner builds the core and
// takes the key of its run.  A class that derives from the core of another
// owner, such as OwnerCore<S, Box<int>> with S from the public base of a
// Box, builds no core and takes no key.  The core asks that Owner is a class
// of the namespace foundation or fixy (OwnerOfTheBase), and the rule
// base-namespace refuses such a class in a file outside the base.  So a
// class outside the base that names itself as Owner is refused too.  A state
// can have more than one owner, as AlignedBytesState has.
//
// Order of a move assignment
// The source can live inside the value that the target holds, as in
// head = move(head->next): the end of the old value of head ends the source.
// So the assignment does these steps, in this order:
//
//   1. It reads the state of the source.
//   2. It writes the emptied state into the source.
//   3. It reads the old state of the target.
//   4. It writes the state of step 1 into the target.
//   5. It releases the old state of step 3.
//
// No read of the source comes after the release, and code that the release
// runs sees the new value in the target.  A self-move needs no test of the
// address: step 3 reads the emptied state of step 2, so step 5 releases
// nothing, and step 4 gives the value back.
//
// Code of an element
// The end of an element, its move and its assignment can be code of a caller.
// Such code can reach the owner of the element through a second name: a static
// owner, a Ref, or a guard that takes itself out of a registry.  So an owner
// runs such code only while its state names no ended element and no element
// that moves.  The end of an owner takes the state out, and leaves the emptied
// state, before it releases the value.  Code that the release runs then sees an
// empty owner.  reset_() and a move assignment have the same order.  A value
// that such code puts into an owner in its end leaks, because the end of the
// owner is at its last step.
//
// Outside the base, the kind loan-key-static of the compiler plugin refuses a
// static or a thread_local object that reaches such an owner.  Inside the base,
// in an object that CRUCIBLE_PROCESS_WIDE marks, in a PROBE region, and for a
// Ref or a registry that the element holds, only this order gives protection
// against such a second name at run time.
//
// The element of the facts of a state tells if its release runs such code: the
// release does when the end of that element does, and bytes with no object have no
// element.  A state that names no facts states it.  It states the member
// runs_element_code as false when its release runs no such code, or it names the
// type of the elements that it ends in the member type released_element.  The end
// of an owner whose release runs none releases the state in place, and writes
// nothing.  A state that names neither keeps the order above.
//
// A move of an owner on the core copies a state and runs no code of a caller,
// and the end of a moved-from owner releases nothing.  BareOwner tells that fact
// of an owner that holds nothing beside its core and writes no move of its own.
// A class outside the base is no Owner of a core, so it is no bare owner.
// MoveRunsCode, EndRunsCode and AssignRunsCode read that fact through the parts of
// a class: a class that writes no move, no end and no assignment leaves each to
// its parts.  The container of an element reads the three concepts alone, each for
// the event that its door runs.  They tell that no code of a caller runs, and not
// that the event does nothing: the end of a Box of an int runs no such code, and it
// frees the storage.  So a door asks a std trait where it selects whether an end or
// a move exists, and one of the three concepts where it selects a guard.
//
// Copy of a state
// Each copy of a state goes through a local state of the core, and no local
// state is const.  GCC keeps a const local aggregate in memory, and it copies
// an aggregate from memory to memory with one 16-byte access and one 8-byte
// access.  A field that a narrow store wrote then reaches a wide load, and
// the load waits for a store forward that cannot occur.  GCC keeps a local
// state that is not const in registers, so a copy between a state in memory
// and a local reads and writes one field at a time.  An owner that gives its
// state away calls take_state_, which copies in the same way.  The shape
// probe owner_take_and_end of test/shape/core_shapes.cpp holds this code.
//
// The temporary state of a mint can have the same wait.  GCC joins the zero fields of
// an aggregate into one clear of some bytes, and it then keeps the aggregate in
// memory.  The state of an empty SlotMap has three zero counts in a row, so its copy
// has two such loads.  An owner with such a state gives the core the code that builds
// the state (BuildsStateInPlace), and the core builds it in its field, with no
// temporary and no copy.
//
// The build from a state, the moves, the end, take_state_ and reset_ are
// always inline, and so is each constructor of an owner that takes its
// storage, such as the constructor of an UnwrittenBytes.  GCC stops
// the inlining of a unit when the unit grows past --param inline-unit-growth,
// and a call that stays out of line takes the address of a state, which
// then goes through the stack.  So the hot path of an owner does not depend
// on the inline budget of its unit.  The release of a state with facts is always
// inline too: OwnerBlocks::release of foundation/core/Storage.h.
//
// Marker
// A state opts in to the core with the member
//
//   using owner_state_mark = ::foundation::core::OwnerStateMark;
//
// The core refuses a state with no marker, so a record with the functions of
// a state does not become one by accident.  The namespace of a state
// is no part of the gate, so each layer keeps its states in its own
// namespace.
//
// Roster
// Each layer keeps its states in one home namespace: detail::owner of
// foundation::core, and fixy::detail::owner.  The probe of the owners,
// test/foundation/test_core_owner_probe.cpp, names each home in an
// OwnerHomes list and reads the homes through count_owner_roster_gaps, so a
// new owner on the core is in its roster at once.
//
// An owner that does not move, such as a FixedHeapArray, has no move for that
// probe.  Its state is in the second home of foundation::core,
// detail::still_owner.  The proof of the storage facts reads the two homes
// (test/foundation/owner_states.h).
//
// Emptied niche
// An Option of an owner can hold the owner alone, with no tag and no lend
// count, when the emptied state of the owner is the empty value of the
// Option (the emptied form of foundation/core/Choice.h).  The state opts in,
// and the owner gives the two doors of the niche:
//
//   static constexpr bool is_emptied(State const&) noexcept
//                    in the state: true for the state that emptied gives and
//                    for the default state, and false for each state that owns
//   explicit constexpr Owner(emptied_key<Owner> const&) noexcept
//                    in the owner: it builds the default state
//   constexpr bool is_emptied(emptied_key<Owner> const&) const noexcept
//                    in the owner: the statement of the state on its state
//
// Only the reader of the niche in Choice.h builds the key, so no other code
// builds an emptied owner or tests it through the two doors.  The core names
// no friend for the niche.  An owner that opts in gives no public default
// constructor, so a caller holds an emptied owner only after a move.  The
// form also asks that the owner is a bare owner.  Its move then runs no code
// of a caller, and its end and its assignment run such code only after the
// core writes the emptied state or the new state, by the order above.  So
// code of an element that reaches the Option reads it as empty, or as its
// new value.  A linear owner keeps the owning form of its Option.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Equatable.h>
#include <foundation/core/WholeMove.h>
#include <foundation/reflect/Members.h>

#include <cstddef>
#include <meta>
#include <type_traits>

namespace foundation::core {

// The marker of an owner state.  It has no value, so the member type costs
// no byte.
struct OwnerStateMark final {};

// The home namespaces of a roster of owner states.
template <std::meta::info... Homes>
struct OwnerHomes final {
    // The last entry is a sentinel, so an empty list gives an array.
    static constexpr std::meta::info homes[sizeof...(Homes) + 1] = {Homes..., std::meta::info{}};
    static constexpr std::size_t count = sizeof...(Homes);
};

// The state opts in to the core with the marker.  Each clause is its own
// concept, so a refusal names the clause that failed.
template <class State>
concept MarksOwnerState = std::same_as<typename State::owner_state_mark, OwnerStateMark>;

// The facts of a state that holds no storage of the heap, such as a mapping, a thread
// or the run of a region.  The state names them as its facts and keeps a release of
// its own.  The word tells such a state from one that has not named its facts.
struct NoHeapStorage final {};

template <class State>
concept HoldsNoHeapStorage = std::same_as<typename State::facts, NoHeapStorage>;

// A state that names the facts of its storage, so the core gives its blocks back.
template <class State>
concept NamesItsFacts = requires { typename State::facts; } && !HoldsNoHeapStorage<State>;

// The mark of a class whose destructor has a body that ends only its parts: its bases, its
// members, their elements and, in a channel, its contents.  The body gives back no block that
// the class shows nowhere, so a walk of the parts sees each block of the class
// (foundation/alloc/Demand.h).
struct ends_only_its_parts final {};

// A state that releases what it owns itself.
template <class State>
concept ReleasesItself = requires(State const& state) {
    { State::release(state) } noexcept -> std::same_as<void>;
};

// The core reads a state by a copy, writes the default state, and ends the state in
// one form.  A state that names its facts writes no release of its own: such a
// release could give a block back with other facts, with no message.
template <class State>
concept GivesOwnerOperations = std::is_trivially_copyable_v<State> && std::is_nothrow_default_constructible_v<State>
                            && requires(State const& state) {
                                   { State::emptied(state) } noexcept -> std::same_as<State>;
                               } && (NamesItsFacts<State> != ReleasesItself<State>);

// The fields of an owner, with the marker, the emptied state and one form of the
// end, in a namespace of each layer.
template <class State>
concept OwnerState = MarksOwnerState<State> && GivesOwnerOperations<State>;

// The mark of an owner that holds its storage through pointers: a class that is
// not on OwnerCore, or one on OwnerCore whose members move no element, such as a
// SegmentList of elements that hold no borrow.  No door of the class stores a
// pointer or a borrow that a caller gives.  The store check of a frame body
// (foundation/core/CaptureStore.h) reads its type arguments and no member.
// Each member that is not const keeps each object that a borrow of a caller
// can name, until the end of the owner.  So the kind stale-borrow of the rule
// view-escape reads a call of a member as no end of a borrow.  An EpochArena
// ends the objects of an epoch, and only the frame of that epoch can name them.
// A class whose blocks can hold an object of each type names them by a pointer
// to bytes or to void, or a class behind a pointer holds an array of bytes.  The
// blocks of each other class hold the types that its pointers name.
struct owns_its_storage final {};

// The mark of an owner whose move leaves its storage at its address, such as a
// HeapArray, whose elements are in an allocation.  A borrow of the storage then
// stays valid after a move of the owner.  An owner that holds its elements in
// itself, such as a FixedArray, gives them a new address in a move, and it does
// not state the mark.  A Paired of foundation/core/Paired.h asks for it.
struct keeps_storage_in_move final {};

// The mark of an owner whose members keep each block, such as a SegmentList.
// Each member that is not const keeps each object that a borrow of a caller can
// name, until the end of the owner, a move assignment of it or a member that
// takes it by an rvalue reference.  So the kind stale-borrow of the rule
// view-escape reads a call of another member as no end of a borrow.  The mark
// states nothing about the borrows that the owner holds, so an owner of Views
// can state it.  owns_its_storage{} also states that the owner holds no borrow.
// The rule trusts the mark only on a class of the namespace foundation or fixy,
// as it trusts owns_its_storage{}.
struct keeps_its_blocks final {};

// A state whose release gives nothing back, such as the run of a region that
// owns no storage.  It states the member releases_nothing as true, so the end
// of its core is trivial, as the end of its two words was before the core.
template <class State>
concept ReleasesNothing = requires { requires State::releases_nothing; };

// A state that states its emptied state as the empty value of an Option of
// its owner (the emptied niche).
template <class State>
concept StatesEmptiedValue = requires(State const& state) {
    { State::is_emptied(state) } noexcept -> std::same_as<bool>;
};

namespace detail {

struct PartPath;

[[nodiscard]] consteval bool releases_no_code_(std::meta::info state, PartPath const* outer);

// The release of a state that names its facts.  foundation/core/Storage.h defines it
// with OwnerBlocks, and a state gets its facts only from that header.  This header
// does not include it, because an owner with no block of the heap, such as a mapping
// of a file, is on the core too.
template <class State>
CRUCIBLE_INLINE constexpr void release_storage_of_(State const& state) noexcept;

}  // namespace detail

// A state whose release can run code of an element: each state that does not
// state the opposite (the code of an element).
template <class State>
concept RunsElementCode = !detail::releases_no_code_(^^State, nullptr);

// The Owner of a core: a class of the base (owner of a core).  A class
// template gives the namespace of its template.
template <class Owner>
concept OwnerOfTheBase = std::is_class_v<Owner> && ::foundation::reflect::is_class_of_the_base_(^^Owner);

// The code that builds the state of a new owner in the field of its core: a call with no
// argument and no throw that gives the state by value (the copy of a state).
template <class Build, class State>
concept BuildsStateInPlace = requires(Build const& build) {
    { build() } noexcept -> std::same_as<State>;
};

template <OwnerState State, class Owner>
    requires OwnerOfTheBase<Owner>
class OwnerCore;

namespace detail {

// The key of the constructors of a View from raw parts
// (foundation/core/Region.h).  An owner on the core proves its run: its state
// holds the first element and the count of the elements that it owns, and its
// moves and its end keep the two.  OwnerCore is the one friend of the key,
// and it gives the key only to its Owner, through the private run_key_().  So
// only an owner of the base makes a View from raw parts, and the roster of
// the owners names each such class.  The key is in namespace detail, and the
// rule owners keeps each caller outside the base out, also a caller that
// deduces the key from run_key_().
class [[nodiscard]] OwnerRunKey final {
    template <OwnerState State, class Owner>
        requires OwnerOfTheBase<Owner>
    friend class ::foundation::core::OwnerCore;

    constexpr OwnerRunKey() noexcept {}
    constexpr OwnerRunKey(OwnerRunKey const&) noexcept {}

public:
    OwnerRunKey& operator=(OwnerRunKey const&) = delete("a key of the run of an owner lives for one construction");
};

}  // namespace detail

template <OwnerState State, class Owner>
    requires OwnerOfTheBase<Owner>
class OwnerCore {
    // The one class that builds, moves and ends this core, and takes the key
    // of its run (owner of a core).
    friend Owner;
    // The core of an owner of the same state, which takes the state of this one (the
    // owner of a member of foundation/core/Storage.h).
    template <OwnerState OtherState, class OtherOwner>
        requires OwnerOfTheBase<OtherOwner>
    friend class OwnerCore;

    // The key of the constructors of a View from raw parts, for the run that
    // this owner holds (detail::OwnerRunKey).  An owner whose friend needs the
    // key names it in its own private part with `using Core::run_key_;`.
    [[nodiscard]] static constexpr detail::OwnerRunKey run_key_() noexcept { return detail::OwnerRunKey{}; }

    // Ends what the state owns, in the one form of the state.  An owner that takes
    // its state out, such as a Box at its consume, calls it too.
    CRUCIBLE_INLINE static constexpr void release_held_(State const& held) noexcept {
        if constexpr (NamesItsFacts<State>) {
            detail::release_storage_of_(held);
        } else {
            State::release(held);
        }
    }

    constexpr OwnerCore() noexcept = default;
    // The build from a state is always inline, as the moves are.  A build out
    // of line takes the state by its address, so the fields go through memory.
    CRUCIBLE_INLINE constexpr explicit OwnerCore(State const& state) noexcept : state_{state} {}

    // The build of a state in the field itself (the copy of a state): the result of
    // the call is a prvalue, so no temporary holds the state.
    template <BuildsStateInPlace<State> Build>
    CRUCIBLE_INLINE constexpr explicit OwnerCore(Build const& build) noexcept
        : state_(::foundation::linear::call_lent(build)) {}

    // The state moves through a local (the copy of a state).
    CRUCIBLE_INLINE constexpr OwnerCore(OwnerCore&& other) noexcept {
        State taken = other.take_state_();
        state_ = taken;
    }

    // The five steps of the order of a move assignment.  The steps work on
    // the states, so no step builds a second core.  take_state_ does steps
    // 1 and 2.
    CRUCIBLE_INLINE constexpr OwnerCore& operator=(OwnerCore&& other) noexcept {
        State taken = other.take_state_();
        State held = state_;
        state_ = taken;
        release_held_(held);
        return *this;
    }

    // The move and the replacement from an owner of the same state and of another
    // place, such as an owner of a function that goes into a member.  The Owner names
    // the class that it takes.  The steps are those of the two moves above.
    template <class From>
        requires(!std::is_same_v<From, Owner>)
    CRUCIBLE_INLINE constexpr explicit OwnerCore(OwnerCore<State, From>&& other) noexcept {
        State taken = other.take_state_();
        state_ = taken;
    }
    template <class From>
    CRUCIBLE_INLINE constexpr void replace_state_(OwnerCore<State, From>&& other) noexcept {
        State taken = other.take_state_();
        State held = state_;
        state_ = taken;
        release_held_(held);
    }

    OwnerCore(OwnerCore const&) = delete("an owner owns its storage alone: a copy would release it two times");
    OwnerCore&
    operator=(OwnerCore const&) = delete("an owner owns its storage alone: a copy would release it two times");

    // The end of the owner (the code of an element).
    CRUCIBLE_INLINE constexpr ~OwnerCore()
        requires(!ReleasesNothing<State>)
    {
        if constexpr (RunsElementCode<State>) {
            reset_();
        } else {
            release_held_(state_);
        }
    }
    constexpr ~OwnerCore()
        requires ReleasesNothing<State>
    = default;

protected:
    // The fields of the owner.  The owner reads and writes them, and the core
    // moves and releases them.
    State state_{};

    // Gives the state to the caller, and leaves the emptied state in this
    // owner.  The caller then owns what the state owns.
    [[nodiscard]] CRUCIBLE_INLINE constexpr State take_state_() noexcept {
        State taken = state_;
        state_ = State::emptied(taken);
        return taken;
    }

    // Releases the value, and leaves the owner empty.  The owner is empty
    // before the release starts, as in a move assignment.
    CRUCIBLE_INLINE constexpr void reset_() noexcept {
        State held = take_state_();
        release_held_(held);
    }
};

namespace detail {

// True when each code can build the empty class: it carries no annotation
// no_start_over_bytes and no mark closed_tag, its default constructor is
// trivial and public, and each of its bases is such a class.  Such a class
// holds no state and no token, such as a base of doors.  A key, a proof and a
// seal fail the test, because only a door or a constructor of their own
// builds them.  So a copy of bytes that builds a class with such a base
// builds nothing that a door alone gives.  The walks of foundation/core/Scalar.h
// skip such an empty base, and is_bare_owner_ below counts no base of doors.
// Linear in the bases that the walk reaches.
[[nodiscard]] consteval bool is_free_empty_class_at(std::meta::info type) {
    if (!std::meta::annotations_of_with_type(type, ^^::foundation::lifetime::no_start_over_bytes).empty()
        || !std::meta::annotations_of_with_type(type, ^^::foundation::core::closed_tag).empty()
        || !std::meta::is_trivially_default_constructible_type(type)) {
        return false;
    }
    for (std::size_t index = 0; index < base_count(type); ++index) {
        if (!is_free_empty_class_at(base_type_at(type, index))) return false;
    }
    return true;
}

// The base OwnerCore, among the bases of the class, that names the class as
// its Owner, or the null reflection.  The caller gives the list of the bases,
// the private ones too, so a walk asks for the list one time.
// Complexity: O(bases).
template <class Bases>
[[nodiscard]] consteval std::meta::info own_core_of_(std::meta::info type, Bases const& bases) {
    for (std::size_t index = 0; index < bases.size(); ++index) {
        std::meta::info const base = std::meta::dealias(std::meta::type_of(bases[index]));
        bool const is_core = std::meta::has_template_arguments(base) && std::meta::template_of(base) == ^^OwnerCore;
        if (is_core && std::meta::dealias(std::meta::template_arguments_of(base)[1]) == std::meta::dealias(type)) {
            return base;
        }
    }
    return std::meta::info{};
}

// True when the type derives from the core that names it as its Owner, holds
// nothing beside that core and bases of doors, and writes no move and no end of
// its own.  A base of doors is an empty class that each code can build
// (is_free_empty_class_at) and whose copies, moves and end are trivial, such as
// the base of the read verbs of foundation/core/Array.h.  It holds no byte and
// runs no code, so it does not count.  A move constructor with the key of a whole
// move (foundation/core/WholeMove.h) does not count either: the language defaults
// no constructor with a second parameter, so an owner that ends with its holder
// writes it, and its body is the move of the core.  Only a class of the base builds a core,
// so no other class is such an owner.  A class that is only declared is no
// bare owner.  The core is found first, so a class with no core of its own
// reads no annotation of a base.  Complexity: O(bases + members).
[[nodiscard]] consteval bool is_bare_owner_(std::meta::info type) {
    if (!std::meta::is_class_type(type) || !std::meta::is_complete_type(type)) {
        return false;
    }
    auto const everything = std::meta::access_context::unchecked();
    if (!std::meta::nonstatic_data_members_of(type, everything).empty()) {
        return false;
    }
    auto const bases = std::meta::bases_of(type, everything);
    std::meta::info const core = own_core_of_(type, bases);
    if (core == std::meta::info{}) {
        return false;
    }
    for (std::size_t index = 0; index < bases.size(); ++index) {
        std::meta::info const base = std::meta::dealias(std::meta::type_of(bases[index]));
        if (base == core) {
            continue;
        }
        bool const is_door_base = std::meta::is_empty_type(base) && std::meta::is_trivially_copyable_type(base)
                               && is_free_empty_class_at(base);
        if (!is_door_base) {
            return false;
        }
    }
    auto const members = std::meta::members_of(type, everything);
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const member = members[index];
        bool const is_move_or_end = std::meta::is_move_constructor(member) || std::meta::is_move_assignment(member)
                                 || std::meta::is_destructor(member);
        if (is_move_or_end && std::meta::is_user_provided(member) && !takes_whole_move(member)) {
            return false;
        }
    }
    return true;
}

}  // namespace detail

// An owner on the core that is its core and nothing more (the code of an
// element).  A move of it runs no code of a caller, and the end of a moved-from
// one runs none.  A const type and a type that is only declared are none.
template <class T>
concept BareOwner = detail::is_bare_owner_(^^T);

namespace detail {

// The state of the one core that the owner derives from, as the type of the
// result, for a test in an unevaluated operand.  The deduction reads the bases
// and lists no member, so the test costs no walk of the class.
template <class State, class Owner>
[[nodiscard]] constexpr std::type_identity<State> state_of_core_(OwnerCore<State, Owner> const* /*core*/) noexcept {
    return {};
}

}  // namespace detail

// An owner whose state states is_emptied (the emptied niche).  The test lists
// no member of the class, so the choice of the form of an Option reads it for
// each payload, and only an owner that opts in pays for the walks of
// BareOwner.
template <class T>
concept StatesEmptiedOwner = requires {
    requires StatesEmptiedValue<typename decltype(detail::state_of_core_(static_cast<T const*>(nullptr)))::type>;
};

namespace detail {

// The events of the code of an element that a walk asks of a type: the move with
// the end of the moved-from object, the end of a live object, and the copy
// assignment or the move assignment over a live object.
enum class CodeEvent : unsigned char {
    move,
    end,
    assign,
};

// True when a class writes no code of its own for the event, so the event runs the
// one of each part.  One list of the members serves each event.
//   end     the class writes no end
//   move    the class writes no end, no copy constructor and no move constructor,
//           and it has a move constructor that is not deleted.  A class that a
//           template constructor moves has a move constructor with no body too,
//           which the language prefers
//   assign  the class writes no copy assignment and no move assignment, and it has
//           a move assignment that is not deleted.  A class with a written end has
//           no move assignment, and a template assignment of it then takes an
//           rvalue.  A class with a const member, with a reference member, or a
//           union with a member that is not trivial has a deleted one.  Each such
//           class does not leave the assignment to its parts
// Complexity: O(members).
[[nodiscard]] consteval bool leaves_event_to_its_parts_(std::meta::info type, CodeEvent event) {
    bool has_live_move = false;
    auto const members = std::meta::members_of(type, std::meta::access_context::unchecked());
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const member = members[index];
        if (event == CodeEvent::assign) {
            bool const is_move = std::meta::is_move_assignment(member);
            if ((is_move || std::meta::is_copy_assignment(member)) && std::meta::is_user_provided(member)) {
                return false;
            }
            has_live_move = has_live_move || (is_move && !std::meta::is_deleted(member));
            continue;
        }
        bool const is_copy_or_move = std::meta::is_copy_constructor(member) || std::meta::is_move_constructor(member);
        if ((std::meta::is_destructor(member) || (event == CodeEvent::move && is_copy_or_move))
            && std::meta::is_user_provided(member)) {
            return false;
        }
        has_live_move = has_live_move || (std::meta::is_move_constructor(member) && !std::meta::is_deleted(member));
    }
    return has_live_move || event == CodeEvent::end;
}

// True for a class of the base that moves only together with its holder and writes no
// end, such as the columns of a member, or an Option of an owner that stays.  Its move
// takes the key of a whole move (foundation/core/WholeMove.h), moves each part and runs
// nothing else.  The walk trusts that only of a class of the base, as it trusts the
// core.  Complexity: O(members).
[[nodiscard]] consteval bool moves_its_parts_with_a_key_(std::meta::info type) {
    return ::foundation::reflect::is_class_of_the_base_(type) && key_answer_of(type) == KeyAnswer::staying
        && leaves_event_to_its_parts_(type, CodeEvent::end);
}

// The types that a walk of parts is inside of, from the innermost one, each with
// the event that the walk asks of it.  A statement and a bare owner change the
// event in the middle of a walk, so a type stands in the path one time for each
// event.  A step of the walk gives each field, so each field is const.
struct PartPath final {
    std::meta::info const type;
    CodeEvent const event;
    PartPath const* const outer;
};

// True when the event of an object of the type runs no code that a class outside
// the owner core writes.
//   end     the end of a live object
//   move    the move, and the end of a moved-from object
//   assign  the copy assignment and the move assignment over a live object, from an
//           rvalue or from a const lvalue
// The types with no such code: a trivial type, an owner on the core, a class of the
// base that states the type of its code (stated_code_of_), and a class that leaves
// the event to parts of such types (leaves_event_to_its_parts_ and
// moves_its_parts_with_a_key_).  For an
// assignment, the byte seal of foundation/ByteSeal.h is one too: its two
// assignments are written and do nothing.  So a sealed class, which writes no
// assignment of its own, reads by its parts.  The walk knows the seal by its
// reflection, so no other class takes its place.  The assignment of an owner on the
// core releases the old state, so it runs the code that the end runs.
//
// A pair of a type and an event that the walk is inside of, as the element of a tree
// is, adds no code of its own.  The end of a type that is only declared can be code,
// so the walk finds code there and reads no trait of it.  The owner then refuses the
// end with its own message.  Complexity: O(parts).
[[nodiscard]] consteval bool runs_no_code_(std::meta::info spelled, CodeEvent event, PartPath const* outer);

// The class that a pointer to a class with a member type runs_code_of converts
// to, and a pointer to no other class.  The walk has the reflection of a class and
// no type, so it asks for the name through this conversion (stated_code_of_).
// The compiler finds the name with one search, and it keeps the answer for each
// class.  The answer is a filter and no statement: the name can be the member
// type of a base, and a class that names this test as a friend shows a private
// one.
struct CodeTypeTest final {
    template <class Class>
        requires requires { typename Class::runs_code_of; }
    consteval CodeTypeTest(Class*) noexcept {}
};

// The type that the class states (stated_code_of_), or the null reflection.  The
// function asks for the name again in its own scope, so the answer does not
// depend on the scope of the first question of a unit.  The parent of the member
// is the class that declares it, so the member type of a base is no statement,
// also through a using-declaration.  A member that is not public, or that is no
// alias of a template argument, is none either.  Complexity: O(arguments).
template <class Class>
[[nodiscard]] consteval std::meta::info read_stated_code_() {
    if constexpr (requires { typename Class::runs_code_of; }) {
        std::meta::info const type = ^^Class;
        std::meta::info const member = ^^typename Class::runs_code_of;
        if (!std::meta::has_template_arguments(type) || !::foundation::reflect::is_class_of_the_base_(type)) {
            return std::meta::info{};
        }
        if (!std::meta::has_parent(member) || std::meta::parent_of(member) != type || !std::meta::is_public(member)) {
            return std::meta::info{};
        }
        std::meta::info const stated = std::meta::dealias(member);
        auto const arguments = std::meta::template_arguments_of(type);
        for (std::size_t position = 0; position < arguments.size(); ++position) {
            if (std::meta::is_type(arguments[position]) && std::meta::dealias(arguments[position]) == stated) {
                return stated;
            }
        }
    }
    return std::meta::info{};
}

// The kept answer of read_stated_code_ for one class.
template <class Class>
inline constexpr std::meta::info stated_code_v = read_stated_code_<Class>();

// The type that a class states in its public member type runs_code_of, or the
// null reflection.  The statement speaks for the three events of the class:
//   move    the move of the class runs the move of that type, and the end of a
//           moved-from object of it
//   end     the end of the class runs the end of a live object of that type
//   assign  the assignment of the class runs the move and the end of that type,
//           and no assignment of it
// The class runs no other code of a caller in each of them.  So the walk reads the
// move and the end of the class as those of the stated type, and its assign event
// as the two together.  The walk trusts the statement only on a class of the base,
// as it trusts the core, and only when the type is a template argument of the
// class, so the statement names a type that the class holds.  Otherwise the walk
// reads the class by its parts, and a written move, end or assignment is code.  The
// statement is public, so the walk reads no private member.
//
// The read lists no members of a class.  Each frame of a unit gives the walk new
// classes, such as a Record of two ViewMut of a fresh brand, and a list of the
// members of a class costs about 0.5 M compile instructions for each member.  So
// the walk first asks the compiler if the class names the type (CodeTypeTest),
// which costs one search of a name, and most classes end there.  Only a class
// that names the type gets the full read (read_stated_code_), which the unit
// keeps for the class.  The test of the base is a part of the full read, because
// the walk of the scopes of a class costs more than the search of the name.
// Complexity: one search of a name, and O(arguments) for a class that names the
// type.
[[nodiscard]] consteval std::meta::info stated_code_of_(std::meta::info type) {
    if (!std::meta::has_template_arguments(type)
        || !std::meta::is_convertible_type(std::meta::add_pointer(type), ^^CodeTypeTest)) {
        return std::meta::info{};
    }
    std::meta::info const arguments[] = {type};
    return std::meta::extract<std::meta::info>(std::meta::substitute(^^stated_code_v, arguments));
}

// The element of the facts that a state names, or void for bytes with no object.
template <class State>
inline constexpr std::meta::info element_of_facts_ = ^^typename State::facts::element;

// True when the release of an owner state runs no code of an element: the end of the
// element of its facts runs none, or its facts name bytes with no object.  A state
// with no facts, or with NoHeapStorage, states the member runs_element_code as false,
// or it names the type of the elements that its release ends in the member type
// released_element, and the end of that type runs none.
// Complexity: O(members + parts).
consteval bool releases_no_code_(std::meta::info state, PartPath const* outer) {
    auto const members = std::meta::members_of(state, std::meta::access_context::unchecked());
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const member = members[index];
        if (::foundation::reflect::has_identifier_named(member, "facts")
            && std::meta::dealias(member) != ^^NoHeapStorage) {
            std::meta::info const arguments[] = {state};
            std::meta::info const element = std::meta::dealias(
                std::meta::extract<std::meta::info>(std::meta::substitute(^^element_of_facts_, arguments)));
            return std::meta::is_void_type(element) || runs_no_code_(element, CodeEvent::end, outer);
        }
        if (::foundation::reflect::has_identifier_named(member, "runs_element_code")) {
            return !std::meta::extract<bool>(member);
        }
        if (::foundation::reflect::has_identifier_named(member, "released_element")) {
            return runs_no_code_(member, CodeEvent::end, outer);
        }
    }
    return false;
}

consteval bool runs_no_code_(std::meta::info spelled, CodeEvent event, PartPath const* outer) {
    std::meta::info const type = std::meta::remove_cv(std::meta::remove_all_extents(std::meta::dealias(spelled)));
    // A class with a reference member has no assignment, so only a root is a
    // reference in the assign event, and no door assigns through one.
    if (std::meta::is_reference_type(type)) {
        return event != CodeEvent::assign;
    }
    for (PartPath const* step = outer; step != nullptr; step = step->outer) {
        if (step->type == type && step->event == event) {
            return true;
        }
    }
    if (!std::meta::is_complete_type(type)) {
        return false;
    }
    if (event == CodeEvent::assign) {
        // The trait reads the operator that the language selects for an rvalue
        // and for a const lvalue, also when a template assignment takes one.
        if (std::meta::is_trivially_move_assignable_type(type)
            && (std::meta::is_trivially_copy_assignable_type(type) || !std::meta::is_copy_assignable_type(type))) {
            return true;
        }
        if (type == ^^::foundation::lifetime::byte_seal) {
            return true;
        }
    } else if (std::meta::is_trivially_destructible_type(type)
               && (event == CodeEvent::end || std::meta::is_trivially_move_constructible_type(type))) {
        return true;
    }
    if (!std::meta::is_class_type(type)) {
        return false;
    }
    auto const everything = std::meta::access_context::unchecked();
    auto const bases = std::meta::bases_of(type, everything);
    PartPath const here{type, event, outer};
    if (std::meta::info const stated = stated_code_of_(type); stated != std::meta::info{}) {
        if (event != CodeEvent::assign) {
            return runs_no_code_(stated, event, &here);
        }
        return runs_no_code_(stated, CodeEvent::move, &here) && runs_no_code_(stated, CodeEvent::end, &here);
    }
    if (is_bare_owner_(type)) {
        if (event == CodeEvent::move) {
            return true;
        }
        // The core writes the move assignment of a bare owner.  A copy assignment
        // that the owner writes itself is code.
        if (event == CodeEvent::assign && !leaves_event_to_its_parts_(type, event)) {
            return false;
        }
        return releases_no_code_(std::meta::template_arguments_of(own_core_of_(type, bases))[0], &here);
    }
    if (!leaves_event_to_its_parts_(type, event) && !(event == CodeEvent::move && moves_its_parts_with_a_key_(type))) {
        return false;
    }
    for (std::size_t index = 0; index < bases.size(); ++index) {
        if (!runs_no_code_(std::meta::type_of(bases[index]), event, &here)) {
            return false;
        }
    }
    auto const members = std::meta::nonstatic_data_members_of(type, everything);
    for (std::size_t index = 0; index < members.size(); ++index) {
        if (!runs_no_code_(std::meta::type_of(members[index]), event, &here)) {
            return false;
        }
    }
    return true;
}

}  // namespace detail

// The move of a T, or the end of a moved-from T, can be code of a caller (the code
// of an element).  The answer for a type that is only declared is code, and the
// unit keeps it.  The walk of this event reads the move constructor and the end of
// each part, and no assignment: a T with a trivial move constructor and a written
// move assignment reads as no code here.  So a door that trusts MoveRunsCode false
// assigns no T on that arm, unless it also reads AssignRunsCode.  It moves the old
// T out, ends the moved-from T in its slot and starts the new one there (the
// exchange of HeapArray and MaskedArray), or it builds in place (SumSlotOf,
// OptionSlot, SlotMap).
template <class T>
concept MoveRunsCode = !detail::runs_no_code_(^^T, detail::CodeEvent::move, nullptr);

// The end of a live T can be code of a caller (the code of an element).  The answer
// for a type that is only declared is code, and the unit keeps it.
template <class T>
concept EndRunsCode = !detail::runs_no_code_(^^T, detail::CodeEvent::end, nullptr);

// The copy assignment or the move assignment of a T over a live T can be code of a
// caller (the code of an element).  The assignment of an owner releases what the
// target holds, so the answer for an owner on the core is the answer of its end.  A
// door that assigns over a T that it moved from, such as the exchange of a
// HeapArray, releases nothing in an owner, and it asks BareOwner for that.  The
// source is an rvalue or a const lvalue.  The answer for a type that is only
// declared is code, and the unit keeps it.
template <class T>
concept AssignRunsCode = !detail::runs_no_code_(^^T, detail::CodeEvent::assign, nullptr);

}  // namespace foundation::core

namespace foundation::core::detail {

// The home of each state type of an owner of foundation that moves, and the home of
// those that do not.
namespace owner {}
namespace still_owner {}

// The class or the class template that a type names: a specialization gives
// its template.
[[nodiscard]] consteval std::meta::info owner_entity_of_(std::meta::info type) {
    std::meta::info const bare = std::meta::dealias(type);
    return std::meta::has_template_arguments(bare) ? std::meta::template_of(bare) : bare;
}

// The result of a roster check: the classes and class templates of the home
// namespace, the members that exactly one owner covers, and the owners that
// cover no member.  A complete roster has covered == roster and stale == 0.
struct OwnerRosterVerdict {
    std::size_t roster = 0;
    std::size_t covered = 0;
    std::size_t stale = 0;
};

// The state of an owner that derives publicly from a specialization of the
// class template Core, or no reflection when no public base is one.  The
// walks index the lists of a query, as the walks of foundation/core/Scalar.h
// do, and they read only what this function can access.
[[nodiscard]] consteval std::meta::info owner_state_of_(std::meta::info owner, std::meta::info core) {
    auto const bases = std::meta::bases_of(owner, std::meta::access_context::current());
    for (std::size_t index = 0; index < bases.size(); ++index) {
        std::meta::info const type = std::meta::dealias(std::meta::type_of(bases[index]));
        if (std::meta::has_template_arguments(type) && std::meta::template_of(type) == core) {
            return std::meta::template_arguments_of(type)[0];
        }
    }
    return std::meta::info{};
}

// True when the owner writes a public move of its own, so the core does not
// give the order of its moves.
[[nodiscard]] consteval bool has_own_move_(std::meta::info owner) {
    auto const members = std::meta::members_of(owner, std::meta::access_context::current());
    for (std::size_t index = 0; index < members.size(); ++index) {
        std::meta::info const member = members[index];
        bool const is_move = std::meta::is_move_constructor(member) || std::meta::is_move_assignment(member);
        if (is_move && std::meta::is_user_provided(member)) {
            return true;
        }
    }
    return false;
}

// True when the namespace is one of the homes of the list.
template <class HomeList>
[[nodiscard]] consteval bool is_owner_home_(std::meta::info space) {
    for (std::size_t index = 0; index < HomeList::count; ++index) {
        if (HomeList::homes[index] == space) {
            return true;
        }
    }
    return false;
}

// A specialization of OwnerHomes.
template <class HomeList>
inline constexpr bool is_owner_homes_ = false;

template <std::meta::info... Homes>
inline constexpr bool is_owner_homes_<OwnerHomes<Homes...>> = true;

template <class HomeList>
concept OwnerHomeList = is_owner_homes_<HomeList>;

// Compares the members of the home namespaces with the owners that a probe
// runs.  An owner covers the state of its base Core when it writes no move
// of its own.  A member that an owner covers counts one time.  An owner with
// no such base, with a move of its own, with a state outside each home, or
// with the state of an earlier owner is stale.  count_owner_roster_gaps
// calls it with the homes of its caller and OwnerCore, and the stand-in
// roster of the check file with homes and a core of its own.
// Complexity: O((members + owners) * owners), with O(homes) for each home
// test.
template <OwnerHomeList HomeList, std::meta::info Core, class... Owners>
[[nodiscard]] consteval OwnerRosterVerdict verdict_of_owner_roster() {
    // The last entry is a sentinel, so an empty pack gives an array.
    std::meta::info const owners[] = {^^Owners..., std::meta::info{}};
    std::meta::info covered[sizeof...(Owners) + 1]{};
    OwnerRosterVerdict verdict{};
    for (std::size_t index = 0; index < sizeof...(Owners); ++index) {
        std::meta::info const state = owner_state_of_(owners[index], Core);
        bool is_stale = state == std::meta::info{} || has_own_move_(owners[index]);
        std::meta::info const entity = is_stale ? std::meta::info{} : owner_entity_of_(state);
        is_stale = is_stale || !is_owner_home_<HomeList>(std::meta::parent_of(entity));
        for (std::size_t earlier = 0; !is_stale && earlier < index; ++earlier) {
            is_stale = covered[earlier] == entity;
        }
        if (is_stale) {
            ++verdict.stale;
        } else {
            covered[index] = entity;
        }
    }
    for (std::size_t home = 0; home < HomeList::count; ++home) {
        auto const members = std::meta::members_of(HomeList::homes[home], std::meta::access_context::current());
        for (std::size_t position = 0; position < members.size(); ++position) {
            std::meta::info const member = members[position];
            bool const is_class = std::meta::is_class_template(member)
                               || (std::meta::is_type(member) && !std::meta::is_type_alias(member)
                                   && std::meta::is_class_type(member));
            if (!is_class) {
                continue;
            }
            ++verdict.roster;
            for (std::size_t index = 0; index < sizeof...(Owners); ++index) {
                if (covered[index] == member) {
                    ++verdict.covered;
                    break;
                }
            }
        }
    }
    return verdict;
}

}  // namespace foundation::core::detail

namespace foundation::core {

// The gaps of a probe of the owners: the number of states of the homes that
// no owner of the list covers, plus the number of owners of the list that
// are stale.  An owner is stale when it does not derive from OwnerCore,
// writes a move of its own, has a state outside each home, or has the state
// of an earlier owner.  Zero means that each owner state has a probe and
// that no probe is stale.  The probe of the owners asserts zero.
// Complexity: O((members + owners) * owners).
// The home of the owner states of foundation, for an OwnerHomes list.
inline constexpr std::meta::info owner_state_home = ^^detail::owner;

// The home of the states of the owners of foundation that do not move.  No OwnerHomes
// list of a probe of moves names it.
inline constexpr std::meta::info still_owner_state_home = ^^detail::still_owner;

template <detail::OwnerHomeList HomeList, class... Owners>
[[nodiscard]] consteval std::size_t count_owner_roster_gaps() {
    detail::OwnerRosterVerdict const verdict = detail::verdict_of_owner_roster<HomeList, ^^OwnerCore, Owners...>();
    return (verdict.roster - verdict.covered) + verdict.stale;
}

}  // namespace foundation::core
