#pragma once

// The storage door of the owners of the base: one take and one give, which
// derive the layout, the size class, the clear of a secret and the form of the
// path from the facts that an owner states about its storage.
//
//   OneObject<T>                   the facts of one object of T
//   ConstantCount<T, Count, Align> the facts of Count elements, a constant
//   BoundedCount<T, Align>         the facts of a count of the run time, which a
//                                  SlotCount of foundation/alloc/Layout.h bounds
//   UntypedBytes<Bytes, Align>     the facts of storage with no object in it
//   SharedRuns<Place, Align, Runs...>
//                                  the facts of some runs of one count in one block
//   StoragePlace<Place>            the gate of the token of a place (the place)
//   WithHolder, UntilReplaced, HandedOn
//                                  the words that say when the block of a member ends
//                                  (the owner of a member)
//   OwnerPlace<Place>              the gate of the place of an owner class: a place of
//                                  storage, or a word of a member
//   StorableObject<T>              the gate of an object that an owner builds in
//                                  storage: its class deletes no operator new, or
//                                  it moves
//   SameStorage<Facts, Other>      true when the two name one constant layout
//   PlaceRight<Place>              the proof of one take that its caller holds the
//                                  token of the place
//   take_storage_<Facts>(alloc)    the storage of a constant layout
//   take_storage_<Facts>(alloc, count)
//                                  the storage of count elements, or the block of count
//                                  rows of some runs, with the start of each run
//   try_take_storage_<Facts>(alloc), try_take_storage_<Facts>(alloc, count)
//                                  the same, or the reason of a refusal
//   take_zeroed_storage_, try_take_zeroed_storage_
//                                  the two takes of a count whose bytes read zero
//   clear_ended_<Facts>(first)    the clear of a block whose object ended, when
//                                  the element holds a secret
//   HeldBlock<Facts>               one block that an owner holds: its first element,
//                                  and its count where the facts have one
//   OwnerBlocks::release(state)    ends the elements of an owner state and gives its
//                                  blocks back (the blocks of an owner)
//   OwnerBlocks::give_blocks(state)
//                                  gives its blocks back and ends no element
//
// Facts
//   An owner names its facts one time, in the member type facts of its state.  Its
//   take reads that name, and the give reads it from the type of the state (the
//   blocks of an owner).  So the two always name one layout.  The owner names
//   no size class and no front of a heap.  Naming the facts of T completes no T,
//   so the owner of an object of a declared type can name them in its state.
//
//   The five templates above are the only facts.  ConstantStorage and
//   BoundedStorage ask for the template by its name, so a class that an owner
//   writes itself is no facts, whatever its members say.  Such a class could give
//   back other bytes than it took, or deny a secret, with no message.
//
//   Two owners can pass one block on: a Box gives its block to a Hole, and a Hole
//   gives it to a Box.  The facts of the take and the facts of the give then have
//   two names.  The size class is a function of the layout alone, so the block
//   goes home into the bin of its class when the two layouts are equal.  Each
//   such door states SameStorage of its two facts in a static assertion.
//
// Blocks of an owner
//   An owner shows the block that it holds, and it never gives one back.  Its state
//   names the facts and gives these functions:
//
//     block_of(state)              the HeldBlock<facts> of the state, or a block
//                                  with a null first element when it holds none
//     for_each_block(state, visit) the same for a state with some blocks: it calls
//                                  visit with each block that it holds
//     with_block(state, block)     the state with the block in place of its own, for
//                                  a state with one block
//     end_elements(state)          ends the live elements of a state that holds a
//                                  block, where the end of an element does work
//     refuse_change(state)         ends the process while the owner lends its storage,
//                                  where the owner counts its lends
//     slots_for(rows)              the slots of the one block of an owner that holds at most
//                                  rows elements, where that count bounds the block
//                                  (foundation/alloc/Demand.h).  An owner that grows holds
//                                  an old and a new block at one time, so it has no such
//                                  function
//     freed_slots_for(rows)        the same count for an owner whose doors end single
//                                  elements while the block stays, such as a slot map.  It
//                                  stands in place of slots_for: the plugin reads slots_for
//                                  as the fact that each element stays until its owner ends
//
//   OwnerBlocks reads the facts from the type of the state, and the first element and
//   the count from the state.  Its two gives are private.  So no owner writes facts,
//   an address or a count at a give, and a give with other facts than those of its
//   state does not compile.
//
//   The law of a state is block_of(with_block(state, block)) == block.  A state that
//   shows its size in place of its capacity breaks it, and its give would name the
//   wrong size class, with no message.  keeps_block_ asks for the law.
//
//   The order of a release: the refusal of a lent owner, the test of a null first
//   element, the end of the elements, the clear of a secret and the give.
//
// Place
//   The place of the facts is the type of the allocation token.  A take asks for
//   the token, which the mint of the owner got from its caller, so no owner takes
//   storage with no capability.  A give asks for none: a destructor has no token,
//   and a release needs no authority.  It reads the type of the place alone.
//   Two places exist.  Alloc of foundation/core/AllocTag.h is the heap, whose
//   blocks each thread can give back.  HeapPlace of foundation/heap/HeapScope.h is
//   the heap of an open scope, whose blocks only its thread gives back, inside the
//   scope.  A place is a parameter of the facts, so no owner holds a byte for it.
//
//   The arms of Alloc stand in this header.  Each other place holds its take and its
//   give in the class of its token, and PlaceDoor calls them.  HeapPlace is a part of
//   the heap, so it holds only the bin of the scope, and the arms of Alloc serve each
//   layout with no inline class for it.  A take of a count of the run time has only the
//   arm of Alloc, and a static assertion refuses each other place there.
//
//   An owner writes PlaceRight<typename Facts::place> in the signature of its
//   constructor and passes it to the take.  So an owner of another place writes the
//   same words, and no owner reads what the right carries.
//
// Owner of a member
//   An owner in a class says when its block ends, with one of three words as its place:
//
//     struct Model {
//         Box<Graph, WithHolder> graph;            // ends when the Model ends
//         HeapArray<Slot, UntilReplaced> slots;    // the same, or when a new array comes in
//         Box<Plan, HandedOn> plan;                // can go to a different owner
//     };
//     Model model{.graph = mint_box<Graph>(alloc), .slots = {}, .plan = std::move(plan)};
//     model.slots = mint_heap_array<Slot>(alloc, count, Slot{});
//     Model next{std::move(model)};                // the three blocks move along
//     Box<Graph> out{std::move(next.graph)};       // does not compile
//
//   WithHolder and UntilReplaced name owners that move only together with their holder,
//   through the key of a whole move (foundation/core/WholeMove.h).  An owner of a function
//   goes into such a member at the build of the member.  With UntilReplaced it can also go
//   in later, by an assignment, which ends the old block.  No code moves the block out, so
//   the member keeps its block for as long as its holder lives and does not move.
//   HandedOn is a second name of Alloc, so each owner of a function has it.  A member with
//   no word has it too.
//
//   Each word names the heap: the state, the layout and the doors are those of Alloc
//   (block_place_t).  So an owner with a word has the bytes and the code of one with none,
//   and no mint knows a word.  The move of a holder runs no more code of a caller either
//   (MoveRunsCode of foundation/core/Owner.h), so a container of the holder is no larger.
//   A door that takes an owner by a move asks for a StoragePlace, so it takes no owner that
//   stays.  A door that reads an owner in place asks for an OwnerPlace.
//   CRUCIBLE_OWNER_OF_A_MEMBER gives an owner on the core of foundation/core/Owner.h the
//   doors of the words.
//
// Owners with no word
//   An owner that never moves always ends with its holder, so it needs no word:
//   FixedHeapArray, LiveList, KeyedBytes, BumpArena, EpochArena and each Keyed.
//   A Hole and an UnwrittenBytes are steps of a build, and each one ends as a different
//   owner, so they are always handed on.
//   A HeapPlace ends with its scope, and a class that holds a block of it lives in the scope.
//   The owners of pages of the host, such as a PageArray, a ReservedRing, a Window or a
//   NodeSpan of foundation/alloc, hold no block of the heap.  One that must stay in its
//   holder takes the key of a whole move itself.
//   An owner that goes through plain bits, such as the Box of a Vigil in a slot of
//   vessel/torch/vigil_handles.h, leaves its class by release_to_word, so it is handed on.
//
// Limits of the words
//   A member with no word is an owner that is handed on, and nothing at the member shows
//   it.  The same holds for a member whose type is an alias at namespace scope, such as
//   PoolBlock of crucible/PoolAllocator.h: the alias holds the word, or it holds none.
//   A borrow of a local owner that lives on after its owner went into an Option of a member
//   with a word does not compile, although the object keeps its address.  Take the borrow
//   from the member.
//
// Path
//   A constant layout to the largest slot has a size class at compile time.  For
//   it the unit of the owner holds the pop and the push of a bin (the constant
//   blocks of foundation/alloc/HeapFront.h), so the take and the build of the
//   object lie beside each other.  Each other case calls the raw door of
//   foundation/core/Heap.h out of line: an empty bin, a full bin, a block of
//   another heap, a layout past the largest slot and a count of the run time.
//
//   The unit has the two inline parts only when the library foundation takes its
//   blocks from the allocator of the base.  cmake/HeapDoor.cmake gives the
//   constant CRUCIBLE_HEAP_DOOR_INLINE to the library and to each target that
//   links it, in such a build alone.  A unit with no link to foundation has no
//   constant, and it calls out of line, into the arm that its program holds.  So
//   no program takes a block from one allocator and gives it to another one.  This
//   header does not read the macros of the sanitizers for it, because two programs
//   of test/ hold the arm of the C library with no sanitizer.
//
//   An inline function that holds an owner has one body with the constant and
//   another one with no constant, and a linker keeps one of the two.  Both bodies
//   reach the same allocator.  The test heap_door_link_guard makes sure that no
//   program of the tree holds the two forms.
//
// The door is in namespace detail, as the raw door is: code outside the base gets
// storage only from an owner of the base.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/alloc/HeapFront.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Record.h>
#include <foundation/core/WholeMove.h>
#include <foundation/core/Zeroize.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/ConstevalList.h>
#include <foundation/reflect/Members.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail {

// True when the class is a class of the base that states one place of storage.
// Complexity: linear in the annotations of the class.
template <class Place>
[[nodiscard]] consteval bool states_place_() noexcept {
    return ::foundation::reflect::is_class_of_the_base_(^^Place)
        && ::foundation::reflect::typed_annotations_of(^^Place, ^^allocation_place).count == 1;
}

}  // namespace detail

// The class of a token that names a place of storage (the place): a class of the
// base with the annotation allocation_place{}, a brand, and the handle of its
// takes in storage_handle().  It is not trivially copyable, so std::bit_cast
// builds no token.  Without the demand for the handle, a place with a state that
// forgets it would have an empty right, with no message.
template <class Place>
concept StatedPlace = std::is_class_v<Place> && !std::is_trivially_copyable_v<Place>
                   && std::is_nothrow_move_constructible_v<Place> && ::foundation::brand::HasBrand<Place>
                   && requires(Place const& token) { token.storage_handle(); } && detail::states_place_<Place>();

// The gate of a mint that gives an owner in the place of its token.  Alloc comes
// first, so a mint on the heap runs no query of reflection.
//
// This gate is wider than AllocationCapability, and that one stays Alloc alone.  A
// mint moves from the capability to this gate in the change that gives its owner a
// place.  With a wider capability, a mint that knows no place would take the token
// of an arena and give an owner of the heap, with no message.
template <class Place>
concept StoragePlace = AllocationCapability<Place> || StatedPlace<Place>;

// The three words of a member, which say when its block ends (the owner of a member).
// No object of the first two exists.
class WithHolder final : ::foundation::NoObject<WithHolder> {};
class UntilReplaced final : ::foundation::NoObject<UntilReplaced> {};
using HandedOn = Alloc;

// A word whose owner moves only together with its holder.
template <class Place>
concept StayingPlace = std::same_as<Place, WithHolder> || std::same_as<Place, UntilReplaced>;

// The place of the class of an owner: a place of storage, or a word of a member.  A
// mint, and each door that takes an owner by a move, asks for a StoragePlace.  So such
// a door takes no owner that ends with its holder, also when nobody thought of it.
template <class Place>
concept OwnerPlace = StoragePlace<Place> || StayingPlace<Place>;

namespace detail {

// The place that gave the block of an owner, for the facts of its state.  Each word of a
// member names the heap, so an owner of each word has the state of an owner of Alloc.
template <OwnerPlace Place>
using block_place_t = std::conditional_t<StayingPlace<Place>, Alloc, Place>;

// True when an owner of the place Source can take the place of the block of an owner of
// the place Target, whose class is Owner.  The assignment ends the old block, so an owner
// of a linear element takes none.
template <class Owner, class Target, class Source>
concept ReplacesBlock = std::same_as<Target, UntilReplaced> && std::same_as<Source, HandedOn>
                     && !::foundation::linear::is_marked_linear(^^Owner);

}  // namespace detail

// The reasons of the two refusals of an owner of a member.
#define CRUCIBLE_BLOCK_STAYS_REFUSAL                                                                                 \
    "the owner of a member with the word WithHolder or UntilReplaced ends with its holder, so its block goes to no " \
    "other owner: move the whole holder, or give the member the word HandedOn"
#define CRUCIBLE_BLOCK_REPLACED_REFUSAL                                                                               \
    "no other block takes the place of this one: a member with the word UntilReplaced takes an owner of a function, " \
    "a member with the word WithHolder takes none, and an owner of a linear element takes none"

// The doors of an owner whose place is a word of a member (the owner of a member), for the
// public part of the class template OwnerClass on the core of foundation/core/Owner.h.
// The class has the parameter Place, and its two own moves ask for !StayingPlace<Place>.
// The arguments after the name are the type of the owner with the place End.  Such as:
//
//     CRUCIBLE_OWNER_OF_A_MEMBER(HeapArray, HeapArray<T, End, Align>)
//
// The doors are: the move with the key of a whole move, the build from an owner of a
// function, the refusal of a move out, the replacement and its refusal.  The macro names
// the core by the name of its class, because the reader of the walks
// (utils/assay/loop/derive/walk_units.py) takes a short name of a class for each class
// with a member of that name.
#define CRUCIBLE_OWNER_OF_A_MEMBER(OwnerClass, ...)                                                              \
    [[nodiscard]] CRUCIBLE_INLINE constexpr OwnerClass(                                                          \
        OwnerClass&& from, ::foundation::core::WholeMove const& =                                                \
                               ::foundation::core::whole_move_at(std::meta::access_context::current())) noexcept \
        requires ::foundation::core::StayingPlace<Place>                                                         \
        : OwnerClass::OwnerCore{static_cast<OwnerClass&&>(from)} {}                                              \
    template <std::same_as<::foundation::core::HandedOn> End>                                                    \
        requires ::foundation::core::StayingPlace<Place>                                                         \
    [[nodiscard]] CRUCIBLE_INLINE constexpr OwnerClass(__VA_ARGS__&& from) noexcept                              \
        : OwnerClass::OwnerCore{static_cast<__VA_ARGS__&&>(from)} {}                                             \
    template <::foundation::core::StayingPlace End>                                                              \
        requires(!std::same_as<End, Place>)                                                                      \
    OwnerClass(__VA_ARGS__&&) = delete(CRUCIBLE_BLOCK_STAYS_REFUSAL);                                            \
    template <::foundation::core::OwnerPlace End>                                                                \
        requires ::foundation::core::detail::ReplacesBlock<OwnerClass, Place, End>                               \
    CRUCIBLE_INLINE constexpr OwnerClass& operator=(__VA_ARGS__&& from) noexcept {                               \
        this->replace_state_(static_cast<__VA_ARGS__&&>(from));                                                  \
        return *this;                                                                                            \
    }                                                                                                            \
    template <::foundation::core::OwnerPlace End>                                                                \
        requires ::foundation::core::StayingPlace<Place>                                                         \
                  && (!::foundation::core::detail::ReplacesBlock<OwnerClass, Place, End>)                        \
    OwnerClass& operator=(__VA_ARGS__&&) = delete(CRUCIBLE_BLOCK_REPLACED_REFUSAL)

namespace detail {

// True when the class or a base of it deletes a public operator new for one object.  A
// function of a reflection and not a template, because a unit can specialize a
// template.  Complexity: linear in the members of the class and of its bases.
[[nodiscard]] consteval bool deletes_its_new_at_(std::meta::info type) {
    std::meta::access_context const outside = std::meta::access_context::unprivileged();
    std::meta::info const deleted_new = ::foundation::reflect::find_member(type, outside, [](std::meta::info member) {
        return std::meta::is_operator_function(member) && std::meta::operator_of(member) == std::meta::op_new
            && std::meta::is_deleted(member);
    });
    if (deleted_new != std::meta::info{}) return true;
    for (std::meta::info const base : ::foundation::reflect::read_bases(type, outside)) {
        if (deletes_its_new_at_(std::meta::type_of(base))) return true;
    }
    return false;
}

}  // namespace detail

// The gate of an object that an owner builds in storage of a place.  A class with no
// move and with a deleted operator new lives in the frame that builds it, such as a
// CallRef, which borrows a callable of that frame.  An owner builds its object with a
// placement new, which asks no operator new of the class, so the mint of the owner
// asks here.  A class that moves passes with a deleted operator new, such as a
// Permission: the owner holds the object that a frame gave up.  A class that holds a
// CallRef as a member passes too, because it answers for its member.  The trait of the
// move comes last, so it instantiates no move of a class that states nothing about new.
template <class T>
concept StorableObject = !std::is_class_v<T> || !detail::deletes_its_new_at_(^^T) || std::is_move_constructible_v<T>;

// The note of the refused takes of one owner.  A member that must be built in place,
// such as the map of a member tag, cannot come out of a Result.  So its mint takes a
// note: a refused take keeps its reason there, and the mint gives the empty member.  The
// owner hands one note to each such member.  A mint asks the host for nothing when the note
// holds a refusal already, so no later take meets the same limit.  The mint of the owner
// reads the note, and it ends an owner that a refusal left with an empty member.
class TakeNote final {
public:
    constexpr TakeNote() noexcept = default;
    TakeNote(TakeNote const&) = delete("a note belongs to one owner, and a copy would miss a later refusal");
    TakeNote& operator=(TakeNote const&) = delete("a note belongs to one owner, and a copy would miss a later refusal");
    ~TakeNote() = default;

    // Keeps the reason of a refused take.  The first reason stays.
    constexpr void keep(::foundation::alloc::AllocError reason) noexcept {
        if (refusal_.is_none()) refusal_ = Option<::foundation::alloc::AllocError>::some(reason);
    }

    // The reason of the first refused take, or none when the host refused none.
    [[nodiscard]] constexpr Option<::foundation::alloc::AllocError> refusal() const noexcept { return refusal_; }

private:
    Option<::foundation::alloc::AllocError> refusal_{};
};

}  // namespace foundation::core

namespace foundation::core::detail {

// True when a unit holds the pop and the push of a constant layout (the path).
// Each unit of a program has the same value.  After the poison, no code reads the
// constant of the build.
#if defined(CRUCIBLE_HEAP_DOOR_INLINE)
inline constexpr bool kIsHeapDoorInline = true;
#else
inline constexpr bool kIsHeapDoorInline = false;
#endif
#undef CRUCIBLE_HEAP_DOOR_INLINE
#pragma GCC poison CRUCIBLE_HEAP_DOOR_INLINE

// The handle of a place with no state.  The seal closes the two routes over bytes,
// as each handle does.
class NoHandle final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The facts of one object of T, such as the object of a Box.  Each fact below is
// a constant of its class, so the compiler computes it one time for each type,
// where a door first reads it.
template <class T, class Place = Alloc>
struct OneObject final {
    using element = T;
    using place = Place;
    static constexpr ::foundation::alloc::Layout layout = ::foundation::alloc::Layout::of<T>();
    static constexpr bool holds_secret = HoldsSecret<T>;
};

// The facts of Count elements of T at the alignment Align, where the type of the
// owner names the count.
template <class T, std::size_t Count, std::size_t Align = alignof(T), class Place = Alloc>
struct ConstantCount final {
    using element = T;
    using place = Place;
    static constexpr ::foundation::alloc::Layout layout =
        ::foundation::alloc::Layout::of_slots(::foundation::alloc::SlotCount<T, Align>::template constant<Count>());
    static constexpr bool holds_secret = HoldsSecret<T>;
};

// The facts of a count of the run time of elements of T at the alignment Align.
// A SlotCount bounds the count, so a layout holds each one.
template <class T, std::size_t Align = alignof(T), class Place = Alloc>
struct BoundedCount final {
    using element = T;
    using place = Place;
    using count = ::foundation::alloc::SlotCount<T, Align>;
    // The layout of a count that its type proves, for the take.
    [[nodiscard]] static constexpr ::foundation::alloc::Layout layout_of(count slots) noexcept {
        return ::foundation::alloc::Layout::of_slots(slots);
    }
    // The bytes of that layout from the raw word of the count, rounded up to the
    // alignment, for the give.
    [[nodiscard]] static constexpr ByteCount bytes_of(ElementCount elements) noexcept {
        return count::bytes_of(elements);
    }
    static constexpr bool holds_secret = HoldsSecret<T>;
};

// The facts of Bytes bytes at the alignment Align with no object in them, such as
// the storage of a Hole.  Whoever ended an object there cleared its secret first
// (clear_ended_).
template <std::size_t Bytes, std::size_t Align, class Place = Alloc>
struct UntypedBytes final {
    using element = void;
    using place = Place;
    static constexpr ::foundation::alloc::Layout layout = ::foundation::alloc::Layout::of_bytes<Bytes, Align>();
    static constexpr bool holds_secret = false;
};

// The bytes of one row of some runs, with the padding that one row can need.  A block
// holds at least one row, so the padding of its runs is not more than that of its
// rows.  No object of this type lives.
template <class... Runs>
struct RunsRow final {
    unsigned char bytes[((sizeof(Runs) + alignof(Runs) - 1) + ...)]{};
};

// The type of the run Which.
template <std::size_t Which, class... Runs>
using RunAt = Runs...[Which];

// The facts of some runs of one count in one block, such as the values, the free
// stack and the generations of a SlotMap.  Each run starts at its alignment, after the
// run before it.  The block starts at the alignment Align, or at the largest alignment
// of a run.  The element of the facts is that of the first run, which starts the block.
template <class Place, std::size_t Align, class First, class... Rest>
struct SharedRuns final {
    using element = First;
    using place = Place;
    static constexpr std::size_t alignment = [] consteval {
        std::size_t most = Align;
        for (std::size_t const one : {alignof(First), alignof(Rest)...}) {
            if (one > most) most = one;
        }
        return most;
    }();
    // The count of the rows.  It bounds the rows with their padding, so no step of the
    // offsets below wraps, and a layout holds the bytes.
    using count = ::foundation::alloc::SlotCount<RunsRow<First, Rest...>, alignment>;
    // The element of the run Which, the count of the runs, and the starts of the runs
    // after the first one.
    template <std::size_t Which>
    using run = RunAt<Which, First, Rest...>;
    static constexpr std::size_t run_count = 1 + sizeof...(Rest);
    using other_starts = Record<Rest*...>;

    // The offset of the run Which from the start of the block.  The offset past the last
    // run is the end of that run.
    template <std::size_t Which>
        requires(Which <= sizeof...(Rest) + 1)
    [[nodiscard]] static constexpr std::size_t offset_of(ElementCount rows) noexcept {
        if constexpr (Which == 0) {
            return 0;
        } else {
            std::size_t const end = offset_of<Which - 1>(rows) + rows.raw() * sizeof(run<Which - 1>);
            if constexpr (Which == sizeof...(Rest) + 1) {
                return end;
            } else {
                constexpr std::size_t step = alignof(run<Which>);
                return (end + (step - 1)) & ~(step - 1);
            }
        }
    }

    // The bytes of the block, rounded up to its alignment, for the give, and the layout
    // of a count that its type proves, for the take.
    [[nodiscard]] static constexpr ByteCount bytes_of(ElementCount rows) noexcept {
        return ByteCount{(offset_of<sizeof...(Rest) + 1>(rows) + (alignment - 1)) & ~(alignment - 1)};
    }
    [[nodiscard]] static constexpr ::foundation::alloc::Layout layout_of(count rows) noexcept {
        using Bytes = ::foundation::alloc::BlockBytes<alignment>;
        return ::foundation::alloc::Layout::of_slots(
            Bytes::check(bytes_of(rows.elements()).raw()).expect("the runs of a bounded count are a layout"));
    }
    static constexpr bool holds_secret = HoldsSecret<First> || (HoldsSecret<Rest> || ...);
};

// True when the type is an instance of one of the templates.  A compare of the
// template asks for no member, and no specialization outside this header can
// answer it.  Each concept below keeps its answer for a type, so the query runs one
// time for each type.  Complexity: O(1).
template <class Facts, std::meta::info... Templates>
[[nodiscard]] consteval bool is_instance_of_() noexcept {
    if constexpr (std::meta::has_template_arguments(^^Facts)) {
        return ((std::meta::template_of(^^Facts) == Templates) || ...);
    } else {
        return false;
    }
}

// The facts of an owner whose layout is a constant (the facts).
template <class Facts>
concept ConstantStorage =
    is_instance_of_<Facts, ^^OneObject, ^^ConstantCount, ^^UntypedBytes>() && StoragePlace<typename Facts::place>;

// The facts of an owner whose count comes from the run time (the facts): one run of
// elements, or some runs of one count.
template <class Facts>
concept RunStorage = is_instance_of_<Facts, ^^BoundedCount>() && StoragePlace<typename Facts::place>;
template <class Facts>
concept SharedStorage = is_instance_of_<Facts, ^^SharedRuns>() && StoragePlace<typename Facts::place>;
template <class Facts>
concept BoundedStorage = RunStorage<Facts> || SharedStorage<Facts>;

// True when a block that the one facts took can go home through the other ones:
// the two name one layout, and thus one size class.
template <class Facts, class Other>
concept SameStorage = ConstantStorage<Facts> && ConstantStorage<Other>
                   && std::same_as<typename Facts::place, typename Other::place> && Facts::layout == Other::layout;

// The proof of one take that its caller holds the token of the place.  The token
// builds it at the call, so a caller passes the token itself.  The token has a
// copy that is not trivial, because std::bit_cast builds a class with a trivial
// one from any byte (foundation/core/AllocTag.h).  The calling convention passes
// such a class by its address, which costs a function out of line a frame and the
// canary of the stack protector.  This proof has a trivial copy, so it costs no
// instruction, and its seal closes the two routes over bytes.
//
// It is a proof for one call and no authority to keep.  Its copy is private, so
// no owner stores one from a parameter or returns one.  Only hand_on_ below gives one
// to a further call.  No mint takes one in place of the token
// (AllocationCapability).  The convention reads
// that the copy is trivial and not who can call it.  A deleted copy would send the
// class through memory.  A cold function of an owner takes the right by value, and
// its caller passes the token.
//
// A place with a state, such as an arena, needs its instance at the take.  The
// type of such a place names the handle itself: its member storage_handle() gives
// one word with a trivial copy, such as a Ref, and the right carries it to the
// door.  Alloc has no such member, so its right is empty.  The seal lies in the
// handle.  A second seal beside it could not share its address, and the right would
// need a second word.
template <StoragePlace Place>
class PlaceRight final {
    // The handle that the token names, or nothing.
    [[nodiscard]] static constexpr auto handle_of_(Place const& token) noexcept {
        if constexpr (requires { token.storage_handle(); }) {
            return token.storage_handle();
        } else {
            return NoHandle{};
        }
    }

public:
    using handle_type = decltype(handle_of_(std::declval<Place const&>()));

    // The conversion is implicit, so the call of a take reads as a use of the
    // token.
    constexpr PlaceRight(Place const& token) noexcept : handle_{handle_of_(token)} {
        static_assert(std::is_trivially_copy_constructible_v<handle_type> && sizeof(PlaceRight) <= sizeof(void*),
                      "the right of a place is one word with a trivial copy, so a take gets it in a register");
        static_assert(!std::is_trivially_copyable_v<handle_type>,
                      "the handle of a place holds a seal, so no copy of bytes builds a right");
    }
    ~PlaceRight() = default;
    PlaceRight& operator=(PlaceRight const&) = delete("the right of a place is a proof for one call");

    // The handle, for the arm of the place in the door below.  No owner reads it.
    [[nodiscard]] constexpr handle_type handle() const noexcept { return handle_; }

private:
    template <StoragePlace Other>
    friend constexpr PlaceRight<Other> hand_on_(PlaceRight<Other> const& right) noexcept;

    constexpr PlaceRight(PlaceRight const&) noexcept = default;

    [[no_unique_address]] handle_type handle_;
};

// The same right for one more call.  An owner whose take lies behind a chain of
// functions out of line, such as the bump of an arena, hands the right on through them.
// The token itself would cost each of these calls an address.  This function is the one
// door that copies a right, so its name marks each owner that hands one on.
template <StoragePlace Place>
[[nodiscard, gnu::always_inline]] inline constexpr PlaceRight<Place> hand_on_(PlaceRight<Place> const& right) noexcept {
    return PlaceRight<Place>{right};
}

// The size class of a constant layout whose pop and push the unit holds, or none
// (the path).
template <ConstantStorage Facts>
inline constexpr Option<::foundation::alloc::SizeClass> inline_class_ =
    kIsHeapDoorInline ? ::foundation::alloc::class_for(Facts::layout) : Option<::foundation::alloc::SizeClass>{};

// The class itself, for the branch that found one.
template <ConstantStorage Facts>
[[nodiscard]] consteval ::foundation::alloc::SizeClass found_inline_class_() noexcept {
    return Option<::foundation::alloc::SizeClass>{inline_class_<Facts>}.expect(
        "the branch of the caller found a class");
}

template <class Facts>
struct HeldBlock;

// The storage of a take that can be refused, or the reason that the heap gives none.
template <class Facts>
using StorageTake = Result<typename Facts::element*, ::foundation::alloc::AllocError>;

// The one class that calls the raw doors of foundation/core/Heap.h, because only it
// names their words (RawDoorWords).  Its members are private.  Its friends are the takes
// below, which ask for the right of a place, and OwnerBlocks, which takes the state of an
// owner.  So no code of the base gets storage with no token, and none gives back an
// address that no state shows.
//
// The members are the arms of the heap of the calling thread, the place Alloc.  They are
// no templates: the layout and the class of an owner are constants at the call, and
// the inliner folds them.  A template would cost the compiler some functions for
// each type of owner.
class StorageDoor final : ::foundation::NoObject<StorageDoor> {
    template <ConstantStorage Facts>
    friend typename Facts::element* take_storage_(PlaceRight<typename Facts::place> const& right) noexcept;
    template <ConstantStorage Facts>
    friend StorageTake<Facts> try_take_storage_(PlaceRight<typename Facts::place> const& right) noexcept;
    template <RunStorage Facts>
    friend typename Facts::element* take_storage_(PlaceRight<typename Facts::place> const& right,
                                                  typename Facts::count count) noexcept;
    template <RunStorage Facts>
    friend StorageTake<Facts> try_take_storage_(PlaceRight<typename Facts::place> const& right,
                                                typename Facts::count count) noexcept;
    template <RunStorage Facts>
    friend StorageTake<Facts> try_take_huge_storage_(PlaceRight<typename Facts::place> const& right, Block block,
                                                     typename Facts::count count, ByteCount written_now) noexcept;
    template <RunStorage Facts>
    friend typename Facts::element* take_zeroed_storage_(PlaceRight<typename Facts::place> const& right,
                                                         typename Facts::count count) noexcept;
    template <RunStorage Facts>
    friend StorageTake<Facts> try_take_zeroed_storage_(PlaceRight<typename Facts::place> const& right,
                                                       typename Facts::count count) noexcept;
    template <SharedStorage Facts>
    friend HeldBlock<Facts> take_storage_(PlaceRight<typename Facts::place> const& right,
                                          typename Facts::count count) noexcept;
    template <SharedStorage Facts>
    friend Result<HeldBlock<Facts>, ::foundation::alloc::AllocError>
    try_take_storage_(PlaceRight<typename Facts::place> const& right, typename Facts::count count) noexcept;
    template <SharedStorage Facts>
    friend HeldBlock<Facts> take_zeroed_storage_(PlaceRight<typename Facts::place> const& right,
                                                 typename Facts::count count) noexcept;
    friend class OwnerBlocks;

    using Bytes = RawDoorWords::Bytes;
    using Alignment = RawDoorWords::Alignment;

    // The two words of a layout.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Bytes bytes_of_(::foundation::alloc::Layout layout) noexcept {
        return Bytes{layout.bytes().raw()};
    }
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Alignment
    alignment_of_(::foundation::alloc::Layout layout) noexcept {
        return Alignment{layout.alignment().value()};
    }

    // The storage of a layout from the raw door.  It is not null: the raw door ends
    // the process at a refusal.  The tree compiles with
    // -fno-delete-null-pointer-checks, so GCC does not read returns_nonnull of that
    // door.  The fact stands here, so an owner that ends in the function of its mint
    // tests no null.
    [[nodiscard]] CRUCIBLE_INLINE static void* take_by_call_(::foundation::alloc::Layout layout) noexcept {
        void* const storage = heap_take_words_(bytes_of_(layout), alignment_of_(layout));
        [[assume(storage != nullptr)]];
        return storage;
    }

    // The same storage with zero in each byte.
    [[nodiscard]] CRUCIBLE_INLINE static void* take_zeroed_(::foundation::alloc::Layout layout) noexcept {
        void* const storage = heap_take_zeroed_words_(bytes_of_(layout), alignment_of_(layout));
        [[assume(storage != nullptr)]];
        return storage;
    }

    // The takes that can be refused.  A refused take asks a second time, for the
    // reason (heap_ask_again_ of foundation/core/Heap.h).
    [[nodiscard]] CRUCIBLE_INLINE static HeapTake try_take_(::foundation::alloc::Layout layout) noexcept {
        void* const storage = heap_try_take_words_(bytes_of_(layout), alignment_of_(layout));
        if (storage == nullptr) [[unlikely]] {
            return heap_ask_again_(bytes_of_(layout), alignment_of_(layout));
        }
        return HeapTake{storage};
    }
    // The same take for a thread that writes its first bytes now and that can wait.  Its second request is the
    // plain one, and a block of that request gets its pages at its first writes.
    [[nodiscard]] static HeapTake try_take_huge_(::foundation::alloc::Layout layout, ByteCount written_now,
                                                 Block block) noexcept {
        void* const storage = heap_try_take_huge_words_(bytes_of_(layout), alignment_of_(layout),
                                                        RawDoorWords::WrittenNow{written_now.raw()}, block);
        if (storage == nullptr) [[unlikely]] {
            return heap_ask_again_(bytes_of_(layout), alignment_of_(layout));
        }
        return HeapTake{storage};
    }
    [[nodiscard]] CRUCIBLE_INLINE static HeapTake try_take_zeroed_(::foundation::alloc::Layout layout) noexcept {
        void* const storage = heap_try_take_zeroed_words_(bytes_of_(layout), alignment_of_(layout));
        if (storage == nullptr) [[unlikely]] {
            return heap_ask_again_zeroed_(bytes_of_(layout), alignment_of_(layout));
        }
        return HeapTake{storage};
    }

    // The raw doors after a miss of the bin.  They are cold, so the call of each site
    // stands in the cold part of its caller, and the hot part holds the pop and the
    // push alone.  The raw doors themselves are not cold: a layout with no class of a
    // bin calls them each time.
    [[nodiscard]] CRUCIBLE_COLD static void* take_after_miss_(Bytes bytes, Alignment alignment) noexcept {
        return heap_take_words_(bytes, alignment);
    }
    [[= ::foundation::core::free_door{}]]
        CRUCIBLE_COLD static void give_after_miss_(void* storage, RawDoorWords::Given given) noexcept {
        heap_release_(storage, given);
    }

    // The storage of a layout of the class: the pop of the bin of the calling thread,
    // or the raw door when the bin is empty.  No block has the address 0.
    [[nodiscard]] CRUCIBLE_INLINE static void* take_by_pop_(::foundation::alloc::Layout layout,
                                                            ::foundation::alloc::SizeClass size_class) noexcept {
        using Door = ::foundation::alloc::detail::ConstantBlockDoor;
        ::foundation::alloc::HeapFront& front = ::foundation::alloc::current_front();
        if (!Door::holds_block(front, size_class)) [[unlikely]] {
            void* const refilled = take_after_miss_(bytes_of_(layout), alignment_of_(layout));
            [[assume(refilled != nullptr)]];
            return refilled;
        }
        void* const storage = __builtin_bit_cast(void*, Door::pop(front, size_class));
        [[assume(storage != nullptr)]];
        return storage;
    }

    // The block of a layout of the class back to its heap: the push of an own block
    // into a bin with room, or the raw door, which makes each check.
    [[= ::foundation::core::free_door{}]]
        CRUCIBLE_INLINE static void give_by_push_(void* storage, ::foundation::alloc::Layout layout,
                                                  ::foundation::alloc::SizeClass size_class) noexcept {
        using Door = ::foundation::alloc::detail::ConstantBlockDoor;
        ::foundation::alloc::HeapFront& front = ::foundation::alloc::current_front();
        ::foundation::alloc::AddressWord const word =
            ::foundation::alloc::strip_tag(__builtin_bit_cast(::foundation::alloc::AddressWord, storage));
        if (!Door::takes(front, size_class, word)) [[unlikely]] {
            give_after_miss_(storage, RawDoorWords::Given{layout});
            return;
        }
        Door::push(front, size_class, word);
    }

    // The block of a layout, and the block of the bytes of a layout, back through the
    // raw door.
    [[= ::foundation::core::free_door{}]]
        CRUCIBLE_INLINE static void give_by_call_(void* storage, ::foundation::alloc::Layout layout) noexcept {
        heap_release_(storage, RawDoorWords::Given{layout});
    }
    [[= ::foundation::core::free_door{}]]
        CRUCIBLE_INLINE static void give_bytes_(void* storage, ByteCount bytes) noexcept {
        heap_release_storage_(storage, Bytes{bytes.raw()});
    }
};

// The storage of a take as a pointer to the element of its facts, or to void for
// bytes with no object.  No object lives in the storage before the owner builds one
// there.  The facts name the element and the layout of the storage together, so the
// one cast of a take stands here, and no owner casts the storage that it gets.
template <class Facts>
[[nodiscard, gnu::always_inline]] inline typename Facts::element* as_storage_of_(void* storage) noexcept {
    return static_cast<typename Facts::element*>(storage);
}

// A place whose storage is a part of the heap: Alloc, and a place that names Alloc as
// the place of its other blocks.  Such a place serves only the layouts of a bin, and
// the arms of Alloc serve each other layout for it.
template <class Place>
concept PartOfTheHeap =
    AllocationCapability<Place> || requires { requires AllocationCapability<typename Place::other_blocks_place>; };

// True when the class of the place serves the take and the give of the facts.  The two
// read this one constant, so a block goes back through the arm that gave it.  A place
// that is no part of the heap serves each layout itself, so none falls through to the
// heap.
template <ConstantStorage Facts>
inline constexpr bool is_served_by_its_place_ =
    !AllocationCapability<typename Facts::place>
    && (inline_class_<Facts>.is_some() || !PartOfTheHeap<typename Facts::place>);

// The door to the storage of a place other than Alloc.  The class of the token of
// such a place is in a header above this one, and it holds the take and the give of
// its storage as two private functions:
//   place_take_<Facts>(handle)    the storage of the facts, which is not null
//   place_give_<Facts>(storage)   the storage of the facts back
// This door is their one caller, and the take and the give below are its two
// callers.  So no code reaches the storage of a place past the clear of a secret.
// A give gets no handle, because a destructor has no token: a place whose give needs
// one proves it in its own class.
class PlaceDoor final : ::foundation::NoObject<PlaceDoor> {
    template <ConstantStorage Facts>
    friend typename Facts::element* take_storage_(PlaceRight<typename Facts::place> const& right) noexcept;
    friend class OwnerBlocks;

    template <ConstantStorage Facts>
    [[nodiscard, gnu::always_inline]] static void*
    take_(typename PlaceRight<typename Facts::place>::handle_type const& handle) noexcept {
        void* const storage = Facts::place::template place_take_<Facts>(handle);
        [[assume(storage != nullptr)]];
        return storage;
    }
    template <ConstantStorage Facts>
    [[= ::foundation::core::free_door{}]] [[gnu::always_inline]] static void give_(void* storage) noexcept {
        Facts::place::template place_give_<Facts>(storage);
    }
};

// Gives the storage of the constant layout of the facts.  The bytes hold no value
// until the caller writes them, and the result is not null.  A place other than
// Alloc gives it from the handle of the right (PlaceDoor).  A place that can refuse
// has no arm here: its takes give an error of the place, through a door of its own
// (the next step).  Complexity: O(1), eleven instructions before a block of the bin.
template <ConstantStorage Facts>
[[nodiscard, gnu::always_inline]] inline typename Facts::element*
take_storage_([[maybe_unused]] PlaceRight<typename Facts::place> const& right) noexcept {
    if constexpr (is_served_by_its_place_<Facts>) {
        return as_storage_of_<Facts>(PlaceDoor::take_<Facts>(right.handle()));
    } else if constexpr (inline_class_<Facts>.is_some()) {
        return as_storage_of_<Facts>(StorageDoor::take_by_pop_(Facts::layout, found_inline_class_<Facts>()));
    } else {
        return as_storage_of_<Facts>(StorageDoor::take_by_call_(Facts::layout));
    }
}

// The same storage of a constant layout, for an owner that takes a refusal as a value.
template <ConstantStorage Facts>
[[nodiscard, gnu::always_inline]] inline StorageTake<Facts>
try_take_storage_(PlaceRight<typename Facts::place> const& /*right*/) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this take");
    CRUCIBLE_TRY(storage, StorageDoor::try_take_(Facts::layout));
    return StorageTake<Facts>{as_storage_of_<Facts>(storage)};
}

// Gives the storage of count elements, with the same promises.  The take of some runs
// gives a block and stands after HeldBlock below.
template <RunStorage Facts>
[[nodiscard, gnu::always_inline]] inline typename Facts::element*
take_storage_(PlaceRight<typename Facts::place> const& /*right*/, typename Facts::count count) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this take");
    return as_storage_of_<Facts>(StorageDoor::take_by_call_(Facts::layout_of(count)));
}

// The same storage, for an owner that takes a refusal as a value (the fallible doors
// of foundation/alloc/Layout.h).
template <RunStorage Facts>
[[nodiscard, gnu::always_inline]] inline StorageTake<Facts>
try_take_storage_(PlaceRight<typename Facts::place> const& /*right*/, typename Facts::count count) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this take");
    CRUCIBLE_TRY(storage, StorageDoor::try_take_(Facts::layout_of(count)));
    return StorageTake<Facts>{as_storage_of_<Facts>(storage)};
}

// The same take, for a thread that writes the first written_now bytes right after it and that
// can wait, as the tag Block shows.  In a run of more than 2 MiB, these bytes get huge pages
// where the host gives them (the huge pages of a take of foundation/alloc/Spans.h).
template <RunStorage Facts>
[[nodiscard]] StorageTake<Facts> try_take_huge_storage_(PlaceRight<typename Facts::place> const& /*right*/, Block block,
                                                        typename Facts::count count, ByteCount written_now) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this take");
    CRUCIBLE_TRY(storage, StorageDoor::try_take_huge_(Facts::layout_of(count), written_now, block));
    return StorageTake<Facts>{as_storage_of_<Facts>(storage)};
}

// The two takes of count elements whose bytes read zero.
template <RunStorage Facts>
[[nodiscard, gnu::always_inline]] inline typename Facts::element*
take_zeroed_storage_(PlaceRight<typename Facts::place> const& /*right*/, typename Facts::count count) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this take");
    return as_storage_of_<Facts>(StorageDoor::take_zeroed_(Facts::layout_of(count)));
}
template <RunStorage Facts>
[[nodiscard, gnu::always_inline]] inline StorageTake<Facts>
try_take_zeroed_storage_(PlaceRight<typename Facts::place> const& /*right*/, typename Facts::count count) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this take");
    CRUCIBLE_TRY(storage, StorageDoor::try_take_zeroed_(Facts::layout_of(count)));
    return StorageTake<Facts>{as_storage_of_<Facts>(storage)};
}

// Writes zero to the bytes of a block whose objects ended, with the kept clear of
// foundation/core/Zeroize.h.  No object lives there, so a zero over the tag of a sum is
// no value of that sum.  So the door carries the mark free_door, as each give does, and
// an owner can hold a type with a secret and a sum.
[[= ::foundation::core::free_door{}]] CRUCIBLE_INLINE void clear_free_bytes_(void* storage, ByteCount bytes) noexcept {
    zeroize_storage_(storage, bytes.raw());
}

// Clears each byte of the storage of an ended object whose type holds a secret
// (HoldsSecret of foundation/core/Zeroize.h), and compiles to nothing for each
// other type.  An owner that ends its object and keeps the storage calls it, so no
// byte of a secret stays in storage with no object.
template <ConstantStorage Facts>
CRUCIBLE_INLINE void clear_ended_(typename Facts::element* first) noexcept {
    if constexpr (Facts::holds_secret) {
        clear_free_bytes_(static_cast<void*>(first), Facts::layout.bytes());
    }
}

// One block that an owner holds (the blocks of an owner).  A null first element
// stands for no block.  The state of an owner keeps the raw word of the count of its
// take, because it is trivially copyable, so the block gives that word.
template <ConstantStorage Facts>
struct HeldBlock<Facts> final {
    typename Facts::element* first = nullptr;

    [[nodiscard]] constexpr bool operator==(HeldBlock const&) const noexcept = default;
};
template <RunStorage Facts>
struct HeldBlock<Facts> final {
    typename Facts::element* first = nullptr;
    ElementCount count{std::size_t{0}};

    [[nodiscard]] constexpr bool operator==(HeldBlock const&) const noexcept = default;
};
// A block of some runs also names the start of each run after the first one, so the law
// of a state holds for each run.
template <SharedStorage Facts>
struct HeldBlock<Facts> final {
    typename Facts::element* first = nullptr;
    ElementCount count{std::size_t{0}};
    typename Facts::other_starts others{};

    [[nodiscard]] constexpr bool operator==(HeldBlock const&) const noexcept = default;
};

// The block of the rows of some runs over storage that the heap gave.  The facts name
// the element and the offset of a run together, so the one cast of a start stands here.
// Each start comes from the storage and not from the first run: the bytes of an element
// can hold the tag of a sum, so no pointer that writes bytes comes from its address.
template <SharedStorage Facts, std::size_t... Others>
[[nodiscard, gnu::always_inline]] inline HeldBlock<Facts>
split_runs_(void* storage, ElementCount rows, std::index_sequence<Others...> /*others*/) noexcept {
    unsigned char* const bytes = static_cast<unsigned char*>(storage);
    return HeldBlock<Facts>{as_storage_of_<Facts>(storage), rows,
                            typename Facts::other_starts{static_cast<typename Facts::template run<Others + 1>*>(
                                static_cast<void*>(bytes + Facts::template offset_of<Others + 1>(rows)))...}};
}

// Gives the block of some runs of count rows, and the same block with bytes that read
// zero.
template <SharedStorage Facts>
[[nodiscard, gnu::always_inline]] inline HeldBlock<Facts>
take_storage_(PlaceRight<typename Facts::place> const& /*right*/, typename Facts::count count) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this take");
    return split_runs_<Facts>(StorageDoor::take_by_call_(Facts::layout_of(count)), count.elements(),
                              std::make_index_sequence<Facts::run_count - 1>{});
}
template <SharedStorage Facts>
[[nodiscard, gnu::always_inline]] inline Result<HeldBlock<Facts>, ::foundation::alloc::AllocError>
try_take_storage_(PlaceRight<typename Facts::place> const& /*right*/, typename Facts::count count) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this take");
    CRUCIBLE_TRY(storage, StorageDoor::try_take_(Facts::layout_of(count)));
    return Result<HeldBlock<Facts>, ::foundation::alloc::AllocError>{
        split_runs_<Facts>(storage, count.elements(), std::make_index_sequence<Facts::run_count - 1>{})};
}
template <SharedStorage Facts>
[[nodiscard, gnu::always_inline]] inline HeldBlock<Facts>
take_zeroed_storage_(PlaceRight<typename Facts::place> const& /*right*/, typename Facts::count count) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this take");
    return split_runs_<Facts>(StorageDoor::take_zeroed_(Facts::layout_of(count)), count.elements(),
                              std::make_index_sequence<Facts::run_count - 1>{});
}

// A state that shows its one block, and a state that shows each of some blocks.  A
// block of other facts than those of the state does not pass.
template <class State>
concept ShowsOneBlock = requires(State const& state) {
    { State::block_of(state) } noexcept -> std::same_as<HeldBlock<typename State::facts>>;
};
template <class State>
concept ShowsEachBlock = requires(State const& state, void (*visit)(HeldBlock<typename State::facts>) noexcept) {
    { State::for_each_block(state, visit) } noexcept -> std::same_as<void>;
};
template <class State>
concept ShowsItsBlocks = ShowsOneBlock<State> != ShowsEachBlock<State>;

// The two statements that a state adds to its blocks.
template <class State>
concept EndsItsElements = requires(State const& state) {
    { State::end_elements(state) } noexcept -> std::same_as<void>;
};
template <class State>
concept RefusesAChange = requires(State const& state) {
    { State::refuse_change(state) } noexcept -> std::same_as<void>;
};

// The one class that gives storage back (the blocks of an owner).  Its gives are
// private, and each public door takes the state of an owner.
class OwnerBlocks final : ::foundation::NoObject<OwnerBlocks> {
    // Gives back one block of a constant layout.  Each object in it ended before the
    // call, and first is not null.  Complexity: O(1), one load of the map and three
    // compares before the push, and one memset for an element that holds a secret.
    template <ConstantStorage Facts>
    CRUCIBLE_INLINE static void give_(HeldBlock<Facts> block) noexcept {
        clear_ended_<Facts>(block.first);
        if constexpr (is_served_by_its_place_<Facts>) {
            PlaceDoor::give_<Facts>(static_cast<void*>(block.first));
        } else if constexpr (inline_class_<Facts>.is_some()) {
            StorageDoor::give_by_push_(static_cast<void*>(block.first), Facts::layout, found_inline_class_<Facts>());
        } else {
            StorageDoor::give_by_call_(static_cast<void*>(block.first), Facts::layout);
        }
    }

    // Gives back one block of a count.  Its spare slots become addressable first (the
    // spare storage of foundation/core/Heap.h).  The clear of a secret covers the
    // bytes of the layout.
    template <BoundedStorage Facts>
    CRUCIBLE_INLINE static void give_(HeldBlock<Facts> block) noexcept {
        static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this give");
        unpoison_slots_(block.first, block.count.raw());
        ByteCount const bytes = Facts::bytes_of(block.count);
        if constexpr (Facts::holds_secret) {
            clear_free_bytes_(static_cast<void*>(block.first), bytes);
        }
        StorageDoor::give_bytes_(static_cast<void*>(block.first), bytes);
    }

public:
    // Gives each block of the state back, and ends no element.  A growable owner calls
    // it with its old state after it moved the elements into a new block.
    template <class State>
        requires ShowsItsBlocks<State>
    CRUCIBLE_INLINE static constexpr void give_blocks(State const& state) noexcept {
        using Facts = typename State::facts;
        if constexpr (ShowsOneBlock<State>) {
            HeldBlock<Facts> const block = State::block_of(state);
            if (block.first != nullptr) give_<Facts>(block);
        } else {
            State::for_each_block(state, [](HeldBlock<Facts> block) noexcept { give_<Facts>(block); });
        }
    }

    // Ends the elements of the state and gives its blocks back.  A state that holds no
    // block ends nothing, and its owner can still refuse the change.  The core of the
    // owners calls it (foundation/core/Owner.h).  Complexity: the ends of the
    // elements, and one give for each block.
    template <class State>
        requires ShowsItsBlocks<State>
    CRUCIBLE_INLINE static constexpr void release(State const& state) noexcept {
        using Facts = typename State::facts;
        if constexpr (RefusesAChange<State>) {
            State::refuse_change(state);
        }
        if constexpr (ShowsOneBlock<State>) {
            HeldBlock<Facts> const block = State::block_of(state);
            if (block.first == nullptr) return;
            if constexpr (EndsItsElements<State>) {
                State::end_elements(state);
            }
            // Where the element is only declared, end_elements refuses the end with its
            // message, and the size of the element gives no second error.
            if constexpr (std::is_void_v<typename Facts::element> || requires { sizeof(typename Facts::element); }) {
                give_<Facts>(block);
            } else {
                static_assert(EndsItsElements<State>, "an owner ends only where the type of its element is complete");
            }
        } else {
            if constexpr (EndsItsElements<State>) {
                State::end_elements(state);
            }
            State::for_each_block(state, [](HeldBlock<Facts> block) noexcept { give_<Facts>(block); });
        }
    }
};

// The release that the core of the owners declares, for a state that names its facts.
template <class State>
CRUCIBLE_INLINE constexpr void release_storage_of_(State const& state) noexcept {
    static_assert(ShowsItsBlocks<State>,
                  "an owner state that names facts shows its blocks: block_of gives a HeldBlock of those facts, or "
                  "for_each_block visits each one, and not both");
    OwnerBlocks::release(state);
}

// True when a state with one block shows the block that it took (the law of a state).
// Complexity: O(1).
template <ShowsOneBlock State>
[[nodiscard]] constexpr bool keeps_block_(HeldBlock<typename State::facts> block) noexcept {
    return State::block_of(State::with_block(State{}, block)) == block;
}

}  // namespace foundation::core::detail
