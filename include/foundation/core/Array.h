#pragma once

// The arrays of the Region family: an owner of exactly N elements, and an
// owner of a count of elements on the heap that its mint fixes.
//
//   FixedArray<T, N>    N elements inline, in the object itself
//   HeapArray<T, Place, Align>
//                       count elements on the heap, at the alignment Align
//   MaskedArray<T, Place, Align>
//                       a power-of-two count of elements on the heap, read
//                       at a masked key with no check
//
// A FixedArray fills each element at its construction.  The default
// constructor value-initializes each element, so an array of integers holds
// zeros, and the constructor with N arguments initializes each element from
// its argument.  A list of fewer than N arguments is refused, so no tail of
// an array is left with a value that no code chose.
//
// Reads
//   size()              N, a constant
//   view()              the View<T const, N> of the elements: the door to a
//                       View for code outside the base.  A View of a
//                       temporary array is refused, because it would dangle
//                       at the end of the full expression
//   for (x : array)     each element, in order, as T const&
//   at(index)           the element at an Index<N> or at index<I>(), with no
//                       check: the type of the index proves the bound
//   indices()           each Index<N>, in order
//   enumerate()         each element with its Index<N>, in order
// Each read comes from a base of doors below: view(), the loop, get(),
// enumerate() and the iteration verbs from RunReadVerbs, and at() from
// FixedRunDoors.  So each read verb has one definition.
//
// A FixedArray has no operator[], no data() and no pointer to its
// elements, so no read takes an index that no check proved.  An index from
// data goes through Index<N>::check(raw), which gives an Option.  Each read
// gives a const element.  The value doors write the elements with no body.  A
// holder Keyed of foundation/core/Keyed.h writes one element in a body (the
// element door), and the run through the ViewMut of its frame door.  fill and
// copy of the Region family write the elements through such a ViewMut, or
// through the ViewMut of build_fixed_array (the build door).  So no two Views
// of one array write the same elements.
//
// A FixedArray copies and moves its elements, and it is trivially copyable
// when its element is, so the ABI passes a small array in registers.
//
// The end of a FixedArray ends its elements, from the last.  The count is in the
// type, so no state tells that an element ended, as in a C array.  The end of the
// array is the end of its scope, and the kind stale-borrow of the rule
// view-escape refuses a later use by name.  Only the code of an element can come
// in between (the code of an element of foundation/core/Owner.h), and a read of
// the array by it through a second name reads an ended element.
//
// Value doors
//   array.set(index, value)   the element at an Index<N> becomes value
//   array.exchange(index, value)
//                       the element becomes value, and the door gives the
//                       value that the element held
//   array.update(index, body)
//                       body changes a copy of the element, and the door
//                       then puts the copy in the place of the element and
//                       gives the result of body (the update door)
//   array.build_at(index, fn, args...)
//                       the element becomes the value of fn(args...), built
//                       in its place
//   array.fill(value)   each element becomes value
//   array.copy_from(view)
//                       each element becomes the element of a
//                       View<T const, N> at its position
//   array.copy_window(start, view)
//                       the elements from the position start become the
//                       elements of a View.  A View that does not fit gives
//                       LengthMismatch, and the door then writes nothing
//   array.copy_prefix_at(start, view)
//                       the elements from the position start, a Ranged below
//                       N, become the first elements of a View that fit there,
//                       and the door gives their count, with no Result
//   array.swap(other)   the two arrays exchange the two elements at each index
// A value door lends no element and no run.  Its value comes to it as an
// argument, so no code of the caller runs while the door writes, and no second
// door of the array opens inside it.  So a value door takes no key.  The body
// of update runs while no door writes: it gets a copy of the element, and no
// reference of the door names the storage of the array.  A copy
// gives the array the values that the source held before the copy, also when
// the source is a View of the same array.  A set ends the old value of the
// element, so an element that a holder cannot drop, such as a linear value,
// takes exchange, which gives the old value back.
//
// An array lends its run to a body only in a holder Keyed of
// foundation/core/Keyed.h, whose gate keeps each body away from the holder
// (the loan key of foundation/core/Frame.h).  So does an element that a body
// writes, unless two threads can write it at the same time (the element door).
//
// Build door
//   build_fixed_array<T, N>(body)
//                       a new array of N value-initialized elements: body gets
//                       the ViewMut<T, Fresh, N> of the elements, and the door
//                       gives the array, alone for a body that gives void, and
//                       after the result in a Record for each other body.  The
//                       array has no name until the door gives it, so no code
//                       opens a second frame of it, and the door takes no key.
//                       The door refuses a body that could write the object
//                       that the array initializes, such as the name of the
//                       variable in its own initializer
//
// Heap array
//   The five mints put count elements in storage from the allocation door of
//   foundation/core/Heap.h.  The allocation capability comes first in each
//   mint, so each allocation shows at its call.  The count of the four mints
//   that take one is a HeapCount<T, Align>: a count from zero to the most
//   elements of a layout of T at the alignment Align.  Its doors prove the
//   bound once, where the count enters: constant<N>() at compile time, of()
//   from an array or a slot count of the same element and alignment, and
//   check(raw) for a run-time number.  So the mint tests no count, and a
//   count of one element type is no count of another.  A count of zero
//   allocates nothing.  Each element holds a value before the mint returns.
//
//   mint_heap_array(alloc, count, fill)
//                       count copies of fill
//   mint_heap_array_with<T>(alloc, count, init)
//                       the element at each position built in place from
//                       init(position).  No element moves, so a pinned
//                       element, such as an Atomic, passes
//   mint_heap_array_copy<T>(alloc, source)
//                       a copy of each element of a View, whose count enters
//                       through expect_fits, or of a HeapArray of the same
//                       element and alignment, whose count takes no test
//   mint_heap_array_zeroed<T>(alloc, count)
//                       count elements with zero in each byte.  Each bit
//                       pattern of the element is a value (BitValid)
//   mint_heap_array_written<T>(alloc, count, writer)
//                       count elements of an implicit-lifetime type that
//                       writer(lease) writes through a WriteLease.  The lease
//                       writes the elements in order and has no read, so no
//                       code reads an element before its write.  A writer
//                       that leaves an element with no write, or that gives
//                       an element past the last one, ends the process before
//                       the array exists
//   try_mint_heap_array(alloc, count, fill), try_mint_heap_array_with<T>(alloc,
//   count, init), try_mint_heap_array_zeroed<T>(alloc, count),
//   try_mint_heap_array_written<T>(alloc, count, writer)
//                       the try forms of the four mints that take a count, for
//                       a count from data outside the program, such as a file.
//                       Each takes a raw ElementCount, because it is the
//                       boundary of that count.
//                       Each gives the array, or the AllocError of its storage
//                       (the fallible doors of foundation/alloc/Layout.h), in
//                       place of the end of the process.  Each takes the
//                       concept and the deleted twins of its plain mint
//
//   size(), view(), the loop, get(position), and the iteration verbs, as
//                       a FixedArray gives them: each gives const elements.
//                       No type holds the count of a HeapArray, so it has no
//                       indices() and no enumerate()
//   with_element(position, on_some, on_none)
//                       the element door: on_some gets the element at a
//                       position below size() in place, and on_none runs for
//                       each other position (the element door)
//
// A write of one element takes set, exchange or update, or the element door
// for an element that two threads can write (Synchronized), or the holder
// Keyed of foundation/core/Keyed.h.  A write of the run takes the frame door
// with_mut (the frame door).  So no two Views of one array write the same
// elements.
//
// A HeapArray owns its storage alone.  A move gives the storage to the
// target and leaves the source empty, and the destructor ends each element
// and gives the storage back.  An empty HeapArray, also the default one,
// holds no storage.  A HeapArray of a linear element is linear itself, so
// each path of its holder consumes it.
//
// Option of a HeapArray
//   An Option of a HeapArray takes the owning form, with a flag, and not the
//   emptied form of foundation/core/Choice.h.  The empty array is a real
//   value: a mint of no element and HeapArray{} give it, and some() of it is
//   a full Option.  The emptied form reads the emptied state as none, and the
//   emptied state of a HeapArray is the empty array.  A dangling address for
//   the empty array would set the two apart only at run time: it is no
//   constant expression, so an empty array that a constant evaluation makes
//   would hold null, and some() of it would read as none, with no error.  So
//   the HeapArray states no is_emptied, and its Option keeps its flag.
//
// Masked array
//   mint_masked_array<T, Align>(alloc, count)   the one door: count
//                       elements from their default constructor, so an
//                       element that does not copy passes.  The count is a
//                       MaskedCount, a power of two from 1 to 2^31
//   try_mint_masked_array<T, Align>(alloc, count)
//                       the same array, or the AllocError of its storage
//   size(), view()      as a HeapArray gives them: const elements
//   at_masked(key)      the const element at key & (count - 1), with no check
//   with_masked(key, body)
//                       the element door: body gets the element at
//                       key & (count - 1) in place (the element door)
//   ref_masked(key)     a Ref of the Synchronized element at
//                       key & (count - 1), with no body
//
// A MaskedArray owns its storage as a HeapArray does.  It has no operator[]
// and no pointer to its elements.  A write of one element takes set_masked,
// exchange_masked or update_masked, or with_masked for a Synchronized
// element, or the keyed holder.  A write of the run takes the frame door
// with_mut.
//
// Frame door
//   with_mut(std::move(array), body)   of a HeapArray and of a MaskedArray:
//                       the array moves into the frame, body gets the ViewMut
//                       of the elements, and the door gives the array back.
//                       The move takes a pointer and a count
//   holder.with_mut(body)   of a holder Keyed of a FixedArray
//                       (foundation/core/Keyed.h): body gets the ViewMut of
//                       the elements in place, with the brand of the frame,
//                       and the door gives the result of body.  The door
//                       writes no byte of the array and copies no element
// foundation/core/Frame.h gives the rules of the two forms.
// A FixedArray opens no frame of its own.  Another name of it, such as a
// capture of the body or a Ref, would open a second frame with a second brand,
// and the two frames would write one run.  A holder keeps the one key of its
// frames, and its gate refuses a body that reaches the holder.
//
// Element door
//   array.with_element(index, body)   of a FixedArray: body gets the element
//                       in place, as T&, when two threads can write one
//                       element at the same time (Synchronized of
//                       foundation/Transfer.h), and as T const& in each other
//                       case.  A body that writes an element of each other
//                       type takes update, which gives it a copy
//   with_element(position, on_some, on_none)   of a HeapArray, with a
//                       position that no type proves: on_some gets the
//                       element in place below size(), and on_none runs at or
//                       past it.  The two arms give one type.  One compare.
//                       A door that is not const takes only a Synchronized
//                       element
//   with_masked(key, body)   of a MaskedArray: body gets the element at
//                       key & (count - 1) in place.  The mask keeps each key
//                       below the count, so the door has no none arm.  A door
//                       that is not const takes only a Synchronized element
// The holder Keyed of foundation/core/Keyed.h lends each element of a heap
// array in place through a private slot door of the array, whose one caller is
// the holder.  The result holds no borrow of the element: each borrow in it is a
// loan of an outer call or of the process (BorrowsOnlyFromCalls of
// foundation/core/Choice.h).  So no reference to the element leaves the door,
// and the door gives no View.  A const array gives T const&.  The element door
// of an array calls its body through the arm door call_arm of
// foundation/core/DoorGates.h, so a body that reaches a writer of an array of
// the same type, such as a second door that would give a second reference to
// the element, does not compile.  A body that writes the whole run takes a
// frame door.
//
// The door writes no state of the array.  So two threads can call it on one
// shared array at the same time, and only an element that is safe for
// concurrent writes, such as an Atomic or a pinned cell, makes such calls
// correct.
//
// Lifetime start
//   lifetime::start_as_array<T>(storage, count)
//                       the View of count objects of T whose lifetime starts
//                       over the bytes at storage, with no constructor.  T is
//                       an implicit-lifetime type throughout, the concept of
//                       foundation/Lifetime.h, and each bit pattern of T is a
//                       value (BitValid of foundation/core/Scalar.h).  This
//                       header includes the two and the View, so the door
//                       stands here
//   lifetime::start_as_array<T>(bytes)
//                       the same door over the bytes of a View of unsigned
//                       char or std::byte: the View of the objects of T that
//                       fill the bytes, with no raw address at the call

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Index.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Oracle.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/Storage.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/reflect/Instance.h>

#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

namespace foundation::core {

// The element of an owner of the Region family: an object type that is not
// an array and not cv-qualified, whose destructor does not throw.  A const
// owner gives const elements.
template <class T>
concept OwnedElement = std::is_object_v<T> && !std::is_array_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>
                    && std::is_nothrow_destructible_v<T>;

namespace detail {

// The alignment of the storage of a HeapArray: a power of two, and at least
// the alignment of the element.
template <class T, std::size_t Align>
concept HeapArrayAlignment = Align != 0 && (Align & (Align - 1)) == 0 && Align >= alignof(T);

}  // namespace detail

// The two arrays of this header.  ArrayRefDoor names them as friends, so
// these declarations stand before the door.  Place is the type of the token of
// the storage, or the word of a member that tells when the block ends (the place and
// the owner of a member of foundation/core/Storage.h).  It stands before the
// alignment, because a member names a place more often than an alignment.
template <class T, std::size_t N>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N>
class FixedArray;
template <class T, OwnerPlace Place = Alloc, std::size_t Align = alignof(T)>
    requires OwnedElement<T> && detail::HeapArrayAlignment<T, Align>
class HeapArray;

// The count of the elements of a HeapArray.  The storage of a HeapArray keeps
// one from its mint to its state, so this declaration stands before the
// helpers of the storage, and it gives the default argument of the
// definition below.
template <class T, std::size_t Align = alignof(T)>
    requires ::foundation::alloc::LayoutType<T> && detail::HeapArrayAlignment<T, Align>
class HeapCount;

// The holder template of a keyed owner (foundation/core/Keyed.h).  A HeapArray
// and a MaskedArray name it as a friend, so this declaration stands before the
// arrays.
template <class Owner, class Brand>
class Keyed;

// The read verbs that an owner takes from its base RunReadVerbs (the definition
// below), as the row of the owner in the lend table of
// foundation/core/LendTable.h names them.  Each set holds the verbs of the set
// before it.
enum class ReadVerbSet : std::uint8_t {
    // view() alone.
    view_alone,
    // view(), and begin() and end() of the loop.
    view_and_loop,
    // view(), the loop, get(position), and the iteration verbs reverse(),
    // windows<W>() and chunks<W>().  An owner of a fixed count also takes
    // enumerate().
    all_verbs,
};

// The read verbs of an owner of a run (the definition below).  ArrayRefDoor
// names it as a friend, so this declaration stands before the door.
template <class Owner, class T, std::size_t Extent, std::size_t Bound, ReadVerbSet Verbs>
class RunReadVerbs;

// The key of the read verbs to the run of an owner.  Each owner of the verbs
// gives its run through the hidden friend read_run_(key, owner), and an owner
// with get also gives its first live element through read_first_(key, owner).
// The constructor is private and user-provided, the base RunReadVerbs is the
// one friend, and the key does not copy.  So only the verbs read the run
// through the two friends, and an owner in a different header names no
// friend of this header.  The seal keeps std::bit_cast and the checked
// lifetime start from a key built of bytes (foundation/ByteSeal.h).
class RunReadKey final {
    template <class Owner, class T, std::size_t Extent, std::size_t Bound, ReadVerbSet Verbs>
    friend class RunReadVerbs;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr RunReadKey() noexcept {}

public:
    RunReadKey(RunReadKey const&) = delete("the key of the read verbs stays in the call of the verb that built it");
    RunReadKey&
    operator=(RunReadKey const&) = delete("the key of the read verbs stays in the call of the verb that built it");
};

// The door of the read verbs of an owner to the body of each get of a run and
// to the root stage of enumerate() (RegionRefDoor of
// foundation/core/Region.h).  Its members are private, and the base
// RunReadVerbs is its one friend.  The invariant: the first element and the
// size() of an owner name its live elements only, as the View that view() of
// the owner gives, so get() names a live element.  enumerate() gives the View
// of the N elements of an owner of a fixed count and the fresh brand of its
// call.  A MaskedArray is the second friend: ref_masked gives a live element
// that two threads can write.  A home owner row of utils/rule-table.txt keeps
// this definition in this header.
class ArrayRefDoor final : ::foundation::NoObject<ArrayRefDoor> {
    template <class Owner, class T, std::size_t Extent, std::size_t Bound, ReadVerbSet Verbs>
    friend class RunReadVerbs;
    template <class T, OwnerPlace Place, std::size_t Align>
        requires OwnedElement<T> && detail::HeapArrayAlignment<T, Align>
    friend class MaskedArray;

    // The element, as a Ref of the brand.
    template <::foundation::brand::IsBrand Brand, class T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& element) noexcept {
        return RegionRefDoor::lend_<Brand>(element);
    }

    // The element at position of the count live elements from first, as an
    // Option of a Ref of the brand, or no value at or past the count.
    template <::foundation::brand::IsBrand Brand, class T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr auto element_at_(T* first, std::size_t count,
                                                                    std::size_t position) noexcept {
        return RegionRefDoor::element_at_<Brand>(first, count, position);
    }

    // The root stage of enumerate() over each element of the View of an array,
    // with the brand of the call of the verb.
    template <::foundation::brand::IsBrand Brand, class Element, std::size_t Count>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr auto enumerate_stage_(View<Element, Count> elements) noexcept {
        return RegionRefDoor::enumerate_stage_<Brand>(elements);
    }
};

// The array of a mask of this header.  ArrayFrameOwner names it, so this
// declaration stands before the concept.
template <class T, OwnerPlace Place = Alloc, std::size_t Align = alignof(T)>
    requires OwnedElement<T> && detail::HeapArrayAlignment<T, Align>
class MaskedArray;

// The arrays of this header that the free frame door takes (foundation/core/Frame.h).
// Each owns its elements on the heap alone, and a move gives the storage to
// the target with no copy of an element.  A FixedArray holds its elements
// inline, so a move would copy them: the frame door of a holder Keyed of
// foundation/core/Keyed.h lends them in place.
template <class Owner>
concept ArrayFrameOwner = ::foundation::reflect::IsInstanceOfAny<Owner, ^^HeapArray, ^^MaskedArray>;

namespace detail {

// The callable of the test of MovedFrameOwner: it takes the run of an owner
// and does nothing with it.
template <class T>
struct FrameRunTaker final {
    constexpr void operator()(View<T> /*run*/) const noexcept {}
};

}  // namespace detail

// An owner that lends its run to the free frame door: a class of the base
// whose hidden friend lend_frame_run_(key, owner, lend) gives lend the run of
// its elements for the time of one call, with the key of a frame, and takes
// the run back when the call returns.  HeapArray, MaskedArray, FixedList and
// SmallList state the friend.  A FixedArray states none, because a move would
// copy its elements (ArrayFrameOwner).  The door makes a ViewMut of the run
// that the friend gives, so the test of a class of the base keeps each class
// outside the base out of the door.
template <class Owner>
concept LendsFrameRun =
    ::foundation::reflect::is_class_of_the_base_(^^Owner)
    && requires(detail::FrameKey const& key, Owner& owner, detail::FrameRunTaker<typename Owner::element_type> lend) {
           lend_frame_run_(key, owner, lend);
       };

namespace detail {

// The predicate "a part of the element reaches the type of the element through
// a borrow" on the walk engine of foundation/core/TypeWalk.h.  The walk
// follows a pointer, a reference and each type argument of a borrow to its
// target, and the bases and the members of each other class.  It reads no type
// argument of a class that is no borrow, such as the owner that the core of
// foundation/core/Owner.h names.  A node of the type of the element past the
// root is a hit.  A tag, which the walk cannot read, holds no value, so the
// walk lists no tag.
struct ReachesOwnElement {
    static constexpr WalkRegion at_root = WalkRegion::first;
    static constexpr WalkRegion past_root = WalkRegion::second;

    std::meta::info element{};

    static consteval void list_reached_(TypeWalk& walk, std::meta::info type) {
        WalkNode const reached = reached_node_(type, past_root);
        if (is_class_or_union_(reached.type) && !reached.may_read) return;
        if (std::meta::is_function_type(reached.type)) return;
        walk.push(reached);
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        std::meta::info const type = node.type;
        if (node.region == past_root && type == element) return true;
        if (std::meta::is_pointer_type(type)) {
            list_reached_(walk, std::meta::remove_pointer(type));
            return false;
        }
        if (std::meta::is_array_type(type)) {
            list_reached_(walk, std::meta::remove_all_extents(type));
            return false;
        }
        if (!is_class_or_union_(type) || !node.may_read) return false;
        TypeParts const parts = walk.open(node);
        if (walk.is_stopped()) return true;
        if (parts.is_borrow || parts.is_frame_borrow) {
            PartRun const run = parts.run();
            for (std::size_t index = 0; index < parts.argument_count; ++index) {
                list_reached_(walk, run[index].type);
            }
            return false;
        }
        HeldRun const held = walk.held_parts(node);
        if (walk.is_stopped()) return true;
        for (std::size_t index = 0; index < held.size(); ++index) {
            TypePart const held_part = held[index];
            if (held_part.has(PartFact::was_reference)) {
                list_reached_(walk, held_part.type);
            } else {
                walk.push_held(held_part, past_root);
            }
        }
        return false;
    }
};

// True when a value of the owner holds a borrow (the region in_result of
// HoldsBorrow of foundation/core/Choice.h) or an address (in_bytes) outside
// the nodes of its element type.  The walk reads the class of the owner
// itself, with each base and each member as the class states them.
// Complexity: linear in the distinct types that the owner reaches, at compile
// time only.
template <class Owner>
[[nodiscard]] consteval bool holds_outside_elements_(WalkRegion region) {
    std::meta::info const element = ::foundation::reflect::bare_type(^^typename Owner::element_type);
    return ::foundation::core::detail::run_walk_(HoldsBorrow{std::meta::info{}, element},
                                                 ::foundation::reflect::bare_type(^^Owner), region);
}

// True when the element reaches its own type through a borrow
// (ReachesOwnElement).  Complexity: linear in the distinct types that the
// element reaches, at compile time only.
template <class Element>
[[nodiscard]] consteval bool reaches_own_element_() {
    std::meta::info const element = ::foundation::reflect::bare_type(^^Element);
    return ::foundation::core::detail::run_walk_(ReachesOwnElement{element}, element, ReachesOwnElement::at_root);
}

}  // namespace detail

// An owner whose run no second owner names, from the facts of its type (the
// alias proof of foundation/core/Frame.h).  Each clause reads the class of the
// owner itself, so a partial specialization or a specialized base counts.
//   1. The owner holds no borrow outside its elements, so no View, Ref or
//      pointer of it names a run of another object.  An element that holds a
//      borrow, such as the View of a HeapArray<View<int const>>, is a part of
//      the run that the owner lends.
//   2. Its copy does not compile, or it holds no address outside its
//      elements, so a copy copies the run.  HeapArray, MaskedArray and
//      SmallList do not copy.  A FixedList holds its slots in place.
//   3. An element that holds a borrow does not reach its own type through it.
//      Else the borrow in an element can name a run of elements of another
//      owner, and the owner can lend that run.
// Clause 3 reads only the type of the element, and not each type that the
// element holds in place, such as Inner of struct Elem { Inner part;
// View<Inner> other; }.  That View can name a part of an element of the
// same run, but it opens no alias of two brands:
//   - The owner lends a run of its element type, and a View<Inner> gives no
//     run of Elem.  An owner of the element Inner that holds an Elem fails
//     clause 1.
//   - copy copies the bytes of the elements, and follows no View.
//   - The restrict loop of write_each takes only elements that hold no borrow
//     (RestrictKernel of foundation/core/Region.h).
// So the wider clause would only refuse plain records, such as one of a count
// and a View.
// The type sees no door that gives a second owner of the same storage, such as
// a member of an owner on the core that builds an owner of its own state.
template <class Owner>
concept OwnsLentRun =
    !detail::holds_outside_elements_<Owner>(detail::HoldsBorrow::in_result)
    && (!std::is_copy_constructible_v<Owner> || !detail::holds_outside_elements_<Owner>(detail::HoldsBorrow::in_bytes))
    && (HoldsNoBorrow<typename Owner::element_type> || !detail::reaches_own_element_<typename Owner::element_type>());

// An owner that the free frame door takes by move (foundation/core/Frame.h):
// an owner that lends its run, owns that run alone, and does not stay with a holder
// (the owner of a member of foundation/core/Storage.h).
template <class Owner>
concept MovedFrameOwner = LendsFrameRun<Owner> && OwnsLentRun<Owner> && (!TakesWholeMove<Owner>);

namespace detail {

// The result of the free frame door of an owner that moves, and of the build
// door of a FixedArray: the owner alone for a body that gives nothing, and
// else a Record of the value and the owner.
template <class Body, class Owner, class Brand>
using moved_frame_return_t = frame_return_t<body_result_t<Body&&, ViewMut<typename Owner::element_type, Brand>>, Owner>;
template <class Body, class T, std::size_t N, class Brand>
using built_array_return_t = frame_return_t<body_result_t<Body&&, ViewMut<T, Brand, N>>, FixedArray<T, N>>;

}  // namespace detail

// The free frame door of an owner that moves (the definition below).
// ArrayFrameKeyDoor names it as a friend, so this declaration stands before
// the door, and the default argument of the brand belongs to it.
template <class... Refused, class Owner, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...> && MovedOwner<Owner> && MovedFrameOwner<Owner>
          && FrameBody<Body, typename Owner::element_type, Fresh>
[[nodiscard]] constexpr scope_result_t<Fresh, detail::moved_frame_return_t<Body, Owner, Fresh>>
with_mut(Owner&& owner, Body&& body) noexcept;

// The element of an array that build_fixed_array builds: an element of a
// FixedArray of N with a default constructor that does not throw.
template <class T, std::size_t N>
concept BuildableElement =
    OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && std::is_nothrow_default_constructible_v<T>;

// A body of build_fixed_array that could write no array of the type that the
// door builds: ReachesNoWriterOf of foundation/core/TypeWalk.h with that array
// type as its holder.  The compiler builds the result in the object that the
// call initializes, such as a member of a holder.  So no capture of the body
// reaches, through a reference, a pointer or a borrow, a place that is not
// const and whose type is the array type, at each depth: the array itself, a
// holder of it by value, or an owner or a borrow whose target holds it.  The
// gate judges by type, so it also refuses a body that reaches a different
// array of that type.  A value of the array type in the bytes of the body
// itself is a copy, which is no hit.  A const member is no writer, so a holder
// with a const array member passes.  A class that the walk cannot read stops
// the build.
//
// The gate asks first if the body reaches a writer of an array type that the
// door can build: each FixedArray (BuiltArrayTest).  A body that reaches none
// passes for each array type, and the unit keeps that answer of each capture
// type one time.  Only a body that reaches one asks the walk for its own array
// type.
namespace detail {

// The class that a pointer to each array type of build_fixed_array converts
// to, and a pointer to no other class: a FixedArray.  FixedArray is final, so
// no class derives from one.
struct BuiltArrayTest final {
    template <class T, std::size_t N>
    consteval BuiltArrayTest(FixedArray<T, N>*) noexcept {}
};

}  // namespace detail

template <class Body, class T, std::size_t N>
concept BuildsUnnamedArray = BuildableElement<T, N>
                          && (ReachesNoWriterOfEach<std::remove_reference_t<Body>, detail::BuiltArrayTest>
                              || ReachesNoWriterOf<std::remove_reference_t<Body>, FixedArray<T, N>>);

// The gates of a body of build_fixed_array, which read no call of the body: the
// gates of each frame body, and no object that the array could initialize.
template <class Body, class T, std::size_t N>
concept BuildGates = BuildsUnnamedArray<Body, T, N> && FrameGates<Body>;

// The body of build_fixed_array: a frame callable that passes the gates.
template <class Body, class T, std::size_t N, class Fresh>
concept BuildsFixedArray = BuildGates<Body, T, N> && FrameCallable<Body, T, Fresh, N>;

// The build door of a FixedArray (the definition below).  ArrayFrameKeyDoor
// names it as a friend, so this declaration stands before the door, and the
// default argument of the brand belongs to it.
template <class T, std::size_t N, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...> && BuildsFixedArray<Body, T, N, Fresh>
[[nodiscard]] constexpr scope_result_t<Fresh, detail::built_array_return_t<Body, T, N, Fresh>>
build_fixed_array(Body&& body) noexcept;

// The value doors and the element door of an owner of exactly N elements (the
// definition below).  ArrayFrameKeyDoor names it as a friend, so this
// declaration stands before the door.
template <class Owner, class T, std::size_t N>
class FixedRunDoors;

// The door of the frame doors of this header to the key of the frame doors (the
// doors of the owners above foundation/core/Frame.h).  Its one member is
// private.  The invariant: the free frame door holds a HeapArray, a
// MaskedArray, a FixedList or a SmallList by move in its frame, the owner lends
// its run for the time of the body (MovedFrameOwner), and the door lends that
// run with the scope brand of its call.  The build door lends the run of an
// array that it holds as a local with no other name, with the scope brand of
// its call.  FixedRunDoors reads the run or one element of the owner that the
// call of a value door or of the element door names, for the time of that call.
// The free frame door, the build door and FixedRunDoors are its friends.  A
// home owner row of utils/rule-table.txt keeps this definition in this header.
class ArrayFrameKeyDoor final : ::foundation::NoObject<ArrayFrameKeyDoor> {
    template <class Owner, class T, std::size_t N>
    friend class FixedRunDoors;
    template <class... Refused, class Owner, class Body, ::foundation::brand::IsBrand Fresh>
        requires NamesNoArgument<Refused...> && MovedOwner<Owner> && MovedFrameOwner<Owner>
              && FrameBody<Body, typename Owner::element_type, Fresh>
    friend constexpr auto ::foundation::core::with_mut(Owner&& owner, Body&& body) noexcept
        -> scope_result_t<Fresh, detail::moved_frame_return_t<Body, Owner, Fresh>>;
    template <class T, std::size_t N, class... Refused, class Body, ::foundation::brand::IsBrand Fresh>
        requires NamesNoArgument<Refused...> && BuildsFixedArray<Body, T, N, Fresh>
    friend constexpr auto ::foundation::core::build_fixed_array(Body&& body) noexcept
        -> scope_result_t<Fresh, detail::built_array_return_t<Body, T, N, Fresh>>;

    // The key of the frame doors, for the run of an array that a friend holds.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

namespace detail {

// The type of the parameter at position Position of the list constructor of
// an array: T at each position.
template <class T, std::size_t Position>
using ArrayParameter = T;

// The largest count of an array that has the list constructor.  The
// constructor declares one parameter for each element, and the compiler
// builds that declaration for each array type.  An array of 65536 elements
// then costs more than a second of compile time and 100 MB in each unit that
// names it.  No code writes a list of more than 256 values.
inline constexpr std::size_t max_listed_array_count = 256;

template <class T, std::size_t N, class Positions = std::make_index_sequence<(N <= max_listed_array_count) ? N : 0>>
class ArrayStorage;

// The storage of a FixedArray, and its constructors.  The list constructor
// has exactly N parameters of the type T, so a literal argument converts as
// a function argument does, and no tail of the array is left out.  An array
// of more than max_listed_array_count elements has no list constructor.
template <class T, std::size_t N, std::size_t... Positions>
class ArrayStorage<T, N, std::index_sequence<Positions...>> {
protected:
    // Value-initialized for the default constructor.  The list constructor
    // initializes each element itself.
    T elements_[N]{};

    static_assert(PaddedListFits<T, N>,
                  "FixedArray<T, N> holds a list of more than padded_list_limit (63) elements with a padding bit.  GCC "
                  "clears each padding hole with a store of its own.  Make each padding byte a named member of the "
                  "element");

    // Each element value-initialized: an integer is zero.  The default
    // constructor of FixedArray holds the constraint.  A constraint here is
    // evaluated when the class of the array is complete.  For an element that
    // is a nested class with default member initializers, inside its
    // enclosing class, that point comes before the compiler reads the
    // initializers.  The trait of the element then gives false, and the
    // compiler keeps that answer for the rest of the unit.  The constructor
    // is protected, so the inherited form of it is no default constructor
    // of a FixedArray whose element has none.
    constexpr ArrayStorage() noexcept = default;

public:
    // Each element from its argument, in order.  The constructor of one
    // argument is explicit, so a value of T does not convert to an array of
    // one element.  The bound comes first in the constraint, so an array
    // past the bound reads no trait of its element.
    constexpr explicit(N == 1) ArrayStorage(ArrayParameter<T, Positions>... values) noexcept
        requires(N <= max_listed_array_count) && std::is_nothrow_move_constructible_v<T>
        : elements_{static_cast<T&&>(values)...} {}
};

}  // namespace detail

// The gates of a body of a keyed frame door, which read the captures of the
// body and no call of it: the gates of each frame body (FrameGates of
// foundation/core/DoorGates.h), and no key of the brand of the owner that the
// body reaches (the gate of foundation/core/Frame.h).  The elements T hold no
// key of the brand.
template <class Body, class T, class Brand>
concept KeyedFrameGates = ReachesNoLoanKey<Body, Brand> && ReachesNoLoanKey<T, Brand> && FrameGates<Body>;

// The call of a body of the read door of a holder, such as Keyed of
// foundation/core/Keyed.h: it takes the View of the const elements with no throw, and its result is void, or a
// value that borrows only from calls and fits a Record.  So no View and no
// reference of the run leaves the door.
template <class Body, class Run>
concept KeyedViewCallable = ::foundation::linear::LentNothrowCall<Body&&, Run>
                         && (std::is_void_v<detail::body_result_t<Body&&, Run>>
                             || (BorrowsOnlyFromCalls<detail::body_result_t<Body&&, Run>>
                                 && RecordElement<std::remove_cv_t<detail::body_result_t<Body&&, Run>>>));

// The body of the read door of a holder: a call of KeyedViewCallable that
// passes the gates of a keyed frame body.  It reaches no key of the brand,
// holds no linear value by value and stores no borrow outside the door.
template <class Body, class T, class Brand, class Run>
concept KeyedViewBody = KeyedFrameGates<Body, T, Brand> && KeyedViewCallable<Body, Run>;

// The body of a keyed frame door of an owner whose elements are T and whose
// brand is Brand: a frame callable that passes the gates.  The refused twin of
// a keyed door states KeyedFrameGates alone, as each refused twin does
// (FrameBody of foundation/core/Region.h).
template <class Body, class T, class Brand, class Fresh, std::size_t Extent>
concept KeyedFrameBody = KeyedFrameGates<Body, T, Brand> && FrameCallable<Body, T, Fresh, Extent>;

// A body of a keyed frame door that reaches a key of the brand of its owner:
// the refused twin of each keyed door binds to it, also when the body holds
// the key by value, and also when it holds a linear value.  The twin tests no
// call, as the twin of call_lent does, so it reads no call of an admitted
// body.
template <class Body, class T, class Brand, class Fresh, std::size_t Extent>
concept KeyReachingFrameBody = !ReachesNoLoanKey<Body, Brand>;

// A body of a keyed frame door that reaches no key of the brand of its owner
// and holds a linear value by value: the linear twin of each keyed door binds
// to it.
template <class Body, class T, class Brand, class Fresh, std::size_t Extent>
concept KeyedLinearFrameBody = LinearFrameBody<Body, T, Fresh, Extent> && ReachesNoLoanKey<Body, Brand>;

// A body of a keyed frame door that reaches no key of the brand of its owner
// and stores a borrow outside the frame: the store twin of each keyed door
// binds to it.
template <class Body, class T, class Brand, class Fresh, std::size_t Extent>
concept KeyedStoringFrameBody = StoringFrameBody<Body, T, Fresh, Extent> && ReachesNoLoanKey<Body, Brand>;

// A body of an element door that holds a linear value by value (LinearBody of
// foundation/core/DoorGates.h) and takes the element as Element&: the linear
// twin of each element door binds to it.
template <class Body, class Element>
concept LinearElementBody = LinearBody<Body>;

// A body of an element door that holds no linear value by value and takes the
// element as Element&, and that stores a borrow outside the door or writes an
// element that can keep one (StoringElementOf of foundation/core/DoorGates.h):
// the store twin of each element door binds to it.  A body that only reads such
// an element takes the const door.  The capture facts come before the call.
template <class Body, class Element>
concept StoringElementBody = StoringElementOf<Body, Element> && ::foundation::linear::LentCall<Body&&, Element&>
                          && (StoringBody<Body> || !::foundation::linear::LentCall<Body&&, Element const&>);

namespace detail {

// The target of a pointer, or of a borrow through a View, a ViewMut or a Ref,
// with no cv, or the type itself for each other type.  The type is bare.
[[nodiscard]] consteval std::meta::info target_of_part_(std::meta::info bare) {
    namespace refl = ::foundation::reflect;
    bool const is_borrow = std::meta::has_template_arguments(bare)
                        && (std::meta::template_of(bare) == ^^View || std::meta::template_of(bare) == ^^ViewMut
                            || std::meta::template_of(bare) == ^^Ref);
    if (!std::meta::is_pointer_type(bare) && !is_borrow) return bare;
    if (is_borrow) return ::foundation::transfer::detail::borrow_target_of(bare).node.type;
    return refl::argument_components_of(refl::TypeNode{bare, false}).begin()[0].type;
}

// The predicate of the arguments of build_at on the walk engine of
// foundation/core/TypeWalk.h.  The question of the gate: does an argument name
// a place of the array, or a place of one of its elements, while the new
// element takes the storage of the old one?  The walk reads each part that a
// root holds by value, at each depth, and it tests the target of each pointer,
// reference member and borrow that such a part holds by its type alone: it
// opens no class behind them.
//
// Regions
//   copy    the bytes of an argument by value, and each part that it holds by
//           value.  Such a value is a different object than the array, so a
//           part of the type of the element or of the array is no hit
//   named   the object that an argument names: the referent of a reference
//           argument, or the target of a pointer, a View, a ViewMut or a Ref
//           argument, and each part that it holds by value.  A part of the
//           type of the array is a hit, as in an owner of the array.  A part of
//           the type of the element is no hit, because the element of an array
//           of another class is no element of this array
//
// A hit at each depth: the target of a pointer, of a reference member or of a
// borrow that is the element, the array, or a C array of the element.  The
// root tests of ArgumentsReachNoArrayPart test the object that an argument
// names in the same way, before the walk, apart from a const element, which
// the door reads first (is_clear_argument_): the walk lists no leaf type, and
// the element can be one, such as an int.
//
// A function type and a pointer to member name no place.  A class that states
// by_arguments{} or payload_cell{} of foundation/Transfer.h gives each type
// argument: one by value as a part, and a reference by its target.  A named
// class that the unit does not complete stops the build at the door of the
// engine, and so does each class whose state reflection does not show.  A class
// behind a pointer of a part is never opened, so it stops no build.
struct ReachesArrayPart {
    static constexpr WalkRegion copy = WalkRegion::first;
    static constexpr WalkRegion named = WalkRegion::second;

    // The array type is the one parameter, and the element is its first type
    // argument, so one kept answer serves each root for each array type.
    std::meta::info array{};
    std::meta::info element =
        array == std::meta::info{} ? std::meta::info{} : std::meta::dealias(std::meta::template_arguments_of(array)[0]);

    // True when a place of the type can be the array or one of its elements:
    // the element, the array, or a C array of the element.
    [[nodiscard]] consteval bool names_part_(std::meta::info type) const {
        namespace refl = ::foundation::reflect;
        std::meta::info const inner = refl::bare_type(std::meta::remove_all_extents(refl::bare_type(type)));
        return inner == element || inner == array;
    }

    // A class with no part has no pointer, no reference and no array part, so
    // it is clear with no walk, unless it is a named place of the array type.
    [[nodiscard]] consteval bool is_free(WalkNode const& node) const {
        return !(node.region == named && node.type == array) && ReachesWriter::has_no_part_(node);
    }

    [[nodiscard]] consteval bool visit(TypeWalk& walk, WalkNode const& node) const {
        namespace refl = ::foundation::reflect;
        namespace tr = ::foundation::transfer;
        std::meta::info const type = node.type;
        if (node.region == named && type == array) return true;
        if (std::meta::is_pointer_type(type)) return names_part_(std::meta::remove_pointer(type));
        if (std::meta::is_array_type(type)) {
            walk.push_reached(std::meta::remove_all_extents(type), node.region);
            return false;
        }
        if (!is_class_or_union_(type) || ReachesWriter::has_no_part_(node)) return false;
        // A borrow of the base holds the address of its target and no other
        // place, so its stated target is the whole test, with no read of its
        // members.  A borrow class of another file gives its members.
        TypeParts const& parts = walk.open(node);
        if (walk.is_stopped()) return true;
        if (parts.is_borrow && !parts.is_storage_owner && refl::is_class_of_the_base_(type)) {
            return names_part_(parts.borrow_target);
        }
        HeldRun const held = walk.held_parts(node);
        if (walk.is_stopped()) return true;
        if (std::meta::has_template_arguments(type)
            && (tr::detail::states_by_arguments(type) || tr::detail::states(type, ^^tr::payload_cell))) {
            constexpr refl::SpecializationRead read = refl::SpecializationRead::Instantiating;
            for (refl::TypeNode const& argument : refl::argument_components_of(refl::TypeNode{type, false}, read)) {
                if (argument.was_reference) {
                    if (names_part_(argument.type)) return true;
                } else {
                    walk.push_reached(argument.type, node.region);
                }
            }
        }
        for (std::size_t index = 0; index < held.size(); ++index) {
            TypePart const part = held[index];
            if (!part.has(PartFact::was_reference)) {
                walk.push_held(part, node.region);
            } else if (names_part_(part.type)) {
                return true;
            }
        }
        return false;
    }
};

// True when the argument names no place of the array and no place of one of
// its elements (ReachesArrayPart).  A reference argument names its referent,
// and a const argument that is no reference counts as one: a move of a read of
// the array gives such an xvalue.  A pointer, a View, a ViewMut and a Ref, by
// value or by reference, name their target too (target_of_part_).  Each other
// argument is a value.  A const reference to an element passes, such as
// array.at(index) for the same slot or for another one: the door reads it
// into its frame before the new element takes the slot (ReadBeforeBuild), or
// the function returns before the slot changes.  The walk still reads the
// parts of the element.  The kept answer of each root serves each call of the
// unit with the same argument and array types.  The function is no template,
// so no unit can give the gate a specialization of it.  Complexity: the
// distinct parts that the roots hold by value, one time in a unit.
[[nodiscard]] consteval bool is_clear_argument_(std::meta::info given, std::meta::info array) {
    namespace refl = ::foundation::reflect;
    ReachesArrayPart const predicate{array};
    std::meta::info const bare = refl::bare_type(given);
    bool const is_named = std::meta::is_reference_type(given) || std::meta::is_const_type(given);
    bool const is_const = std::meta::is_const_type(std::meta::remove_reference(given));
    bool const is_const_element = is_const && bare == predicate.element;
    if (is_named && predicate.names_part_(bare) && !is_const_element) return false;
    KeptTests tests = KeptTests::made_for<ReachesArrayPart>(array);
    // A pointer and a borrow hold no part beside the address of their target,
    // so the walk of the target is the whole walk of such an argument.
    std::meta::info const target = target_of_part_(bare);
    if (target != bare) {
        return !predicate.names_part_(target) && is_clear_root_(predicate, target, ReachesArrayPart::named, tests);
    }
    WalkRegion const region = is_named ? ReachesArrayPart::named : ReachesArrayPart::copy;
    return is_clear_root_(predicate, bare, region, tests);
}

}  // namespace detail

// An element that the update door copies out of its slot: a copy and a move of
// it do not throw.  So the array holds a whole element while the body runs.
template <class T>
concept CopiedOutElement = std::is_nothrow_copy_constructible_v<T> && std::is_nothrow_move_constructible_v<T>;

// An element that the update door puts back with a live element in the slot at
// each code of the element.  A nothrow assignment writes the live element of
// the slot.  With no such assignment, the element of the slot ends and the copy
// starts there, so the end and the move run no code of a caller (EndRunsCode and
// MoveRunsCode of foundation/core/Owner.h), and no such code runs between the
// two.  The code of an element can reach its array, through a static array, a
// Ref or a guard that takes itself out of a registry.  It would find an ended
// element in the slot.  The test of the assignment stands first, so an element
// with a nothrow assignment asks no walk.
template <class T>
concept PutBackElement = std::is_nothrow_move_assignable_v<T> || (!MoveRunsCode<T> && !EndRunsCode<T>);

// The element of the update door.
template <class T>
concept UpdatableElement = CopiedOutElement<T> && PutBackElement<T>;

// The element of the update door of an owner of heap storage (a HeapArray or
// a MaskedArray).  The door copies the element out of its slot and puts the
// copy back while the owner holds its storage.  Code of the copy or of the
// assignment could reach the owner through a second name and free the storage
// under the slot (the code of an element of foundation/core/Owner.h).  So the
// element is trivially copyable, and the copy and the put-back run no code.
// The copy is no event of the walk of Owner.h, and the trait also tells that
// the put-back is a copy of bytes, which no predicate of code tells.
template <class T>
concept HeapUpdatableElement = UpdatableElement<T> && std::is_trivially_copyable_v<T>;

namespace detail {

// The test oracle of the update door: the bytes of the element at the start
// of the call, in an OracleCell of foundation/core/Oracle.h.  The cell holds
// the bytes only with the test oracles, and only for an element that is
// trivially copyable.  Each other cell is empty.  The cell does not ask for a
// CopyElement (foundation/core/CopyElement.h): the frame compares its bytes with
// the bytes of the slot and gives them to no one, so an address and a byte with
// no name take no harm.  No secret is trivially copyable (HoldsSecret of
// foundation/core/Zeroize.h).
template <class T>
using LostUpdateCell = OracleCell<T, std::is_trivially_copyable_v<T>>;

// Copies the bytes of slot into the cell, also the padding, so the compare of
// require_unwritten_ reads no byte that the copy did not write.
template <class T>
constexpr void copy_entry_bytes_(LostUpdateCell<T>& cell, T const& slot) noexcept {
    cell.write([&slot](T& entry) noexcept {
        if !consteval {
            __builtin_memcpy(static_cast<void*>(__builtin_addressof(entry)), __builtin_addressof(slot), sizeof(T));
        }
    });
}

// Ends the process with the kind lost_update when the bytes of slot differ
// from the bytes of the cell: the body wrote the element through a second
// name, and the frame puts its copy back over that write.  The site is a
// constant of static storage of the frame.
template <class T>
constexpr void require_unwritten_(LostUpdateCell<T> const& cell, T const& slot, Site const& site) noexcept {
    cell.require(
        [&slot](T const& entry) noexcept {
            if consteval {
                return true;
            } else {
                return __builtin_memcmp(__builtin_addressof(entry), __builtin_addressof(slot), sizeof(T)) == 0;
            }
        },
        OracleKind::lost_update, site);
}

// The frame of one call of update: the copy of the element, which the
// destructor puts back in the place of the element.  The result of the body
// exists before the destructor runs.
template <class T>
    requires UpdatableElement<T>
class UpdateFrame final {
    T& slot_;
    T held_;
    [[no_unique_address]] LostUpdateCell<T> oracle_;

public:
    explicit constexpr UpdateFrame(T& slot) noexcept : slot_{slot}, held_(slot), oracle_{slot} {
        detail::copy_entry_bytes_(oracle_, slot);
    }
    UpdateFrame(UpdateFrame const&) = delete("the frame of update puts its copy back one time");
    UpdateFrame& operator=(UpdateFrame const&) = delete("the frame of update puts its copy back one time");
    // An element with no assignment ends, and the copy starts in its place.
    // Its end and its move run no code of a caller (PutBackElement), so no
    // such code runs while the slot holds no element.
    constexpr ~UpdateFrame() {
        static constexpr Site here{};
        detail::require_unwritten_(oracle_, slot_, here);
        if constexpr (std::is_nothrow_move_assignable_v<T>) {
            slot_ = static_cast<T&&>(held_);
        } else {
            slot_.~T();
            ::new(static_cast<void*>(__builtin_launder(__builtin_addressof(slot_)))) T(static_cast<T&&>(held_));
        }
    }
    // The call of the body with the copy.  It gives the result of the body.
    template <class Body>
    constexpr auto run(Body&& body) & noexcept(::foundation::linear::LentNothrowCall<Body, T&>) {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), held_);
    }
};

}  // namespace detail

// The function of the value door build_at of a FixedArray: it holds no
// state, so the door has no captures to read.  It is a function, a pointer
// to a function, or a class with no member, such as a lambda with no
// capture.  Each value that it reads comes as an argument of the door.
template <class Fn>
concept StatelessMake = std::is_function_v<std::remove_cvref_t<Fn>>
                     || (std::is_pointer_v<std::remove_cvref_t<Fn>>
                         && std::is_function_v<std::remove_pointer_t<std::remove_cvref_t<Fn>>>)
                     || (std::is_class_v<std::remove_cvref_t<Fn>> && std::is_empty_v<std::remove_cvref_t<Fn>>);

// The function and the arguments of build_at: the function gives exactly
// the element with no throw for the arguments, and the element has a trivial
// destructor, so the door ends the old element with no call.
template <class Fn, class Element, class... Args>
concept MakesElementInPlace = ::foundation::linear::LentNothrowCall<Fn&, Args&&...>
                           && std::same_as<::foundation::linear::lent_result_t<Fn&, Args&&...>, Element>
                           && std::is_trivially_destructible_v<Element>;

// The element of build_at that the function builds beside its slot: its move runs no
// code, and it fits in the two registers of a result.  So the move into the slot
// after the call costs no step more than a build in the slot.
template <class T>
concept BuiltBesideItsSlot = std::is_trivially_move_constructible_v<T> && sizeof(T) <= 16;

// No argument of build_at names a place of the array or of one of its
// elements (ReachesArrayPart), so the function reads no element while the new
// element takes its storage.  A value is a different object, so a value of the
// element type or of the array type passes.
template <class Array, class... Args>
concept ArgumentsReachNoArrayPart = (detail::is_clear_argument_(^^Args, std::meta::dealias(^^Array)) && ...);

namespace detail {

// True when a value of the holder holds a part of the type by value, at each
// depth: a base, a data member, or an element of a data member that is an
// array.  A reference member names a different object, so it is no part.  The
// read is the one step of foundation/reflect/TypeComponents.h, which also
// reads a private member and a member of a leaf type.  Complexity: O(parts),
// at compile time only.
[[nodiscard]] consteval bool holds_part_type_(std::meta::info holder, std::meta::info type) {
    namespace refl = ::foundation::reflect;
    constexpr refl::SpecializationRead read = refl::SpecializationRead::Instantiating;
    for (refl::TypeNode const& part : refl::member_components_of(refl::TypeNode{holder, true}, read)) {
        if (part.was_reference) continue;
        std::meta::info const inner = refl::bare_type(std::meta::remove_all_extents(part.type));
        if (inner == type || holds_part_type_(inner, type)) return true;
    }
    return false;
}

// The kept answer of holds_part_type_ for one element type and one type.
template <class Element, class Part>
inline constexpr bool holds_part_type_v = holds_part_type_(^^Element, std::meta::dealias(^^Part));

}  // namespace detail

// An argument of build_at that the door reads into a value of its frame before
// it builds the element in its slot.  The element takes its slot while the
// function runs (no BuiltBesideItsSlot), the argument comes by a const
// reference, and its type is the element type or the type of a part that the
// element holds by value.  So the argument can name the old element or a part
// of it, such as array.at(index) or array.at(index).value, and the function
// would read it after the new element took its storage.
template <class Element, class Arg>
concept ReadBeforeBuild = !BuiltBesideItsSlot<Element> && std::is_const_v<std::remove_reference_t<Arg>>
                       && (std::is_same_v<std::remove_cvref_t<Arg>, Element>
                           || detail::holds_part_type_v<Element, std::remove_cvref_t<Arg>>);

// Each argument that build_at reads into its frame (ReadBeforeBuild) copies as
// its bytes, so the read runs no code.
template <class Element, class... Args>
concept ArgumentsReadBeforeBuild =
    ((!ReadBeforeBuild<Element, Args> || std::is_trivially_copy_constructible_v<std::remove_cvref_t<Args>>) && ...);

// The element of build_at borrows no part of a value that the door reads into its frame
// (ReadBeforeBuild), because that value ends with the call.  The argument itself lives on in the
// caller, and the function never saw it.  The test is by type, as the one of an rvalue argument
// is (BorrowsNoRvalueArgument of foundation/core/Choice.h).
template <class Element, class... Args>
concept BorrowsNoReadArgument =
    ((!ReadBeforeBuild<Element, Args> || BorrowsNoPart<Element, std::remove_cvref_t<Args>>) && ...);

namespace detail {

// The argument that build_at gives to its function: a copy in the frame of an
// argument that the door reads before the build (ReadBeforeBuild), and the
// argument itself otherwise.
template <class Element, class Arg>
[[nodiscard]] constexpr decltype(auto) read_before_build_(Arg&& arg) noexcept {
    if constexpr (ReadBeforeBuild<Element, Arg>) {
        std::remove_cvref_t<Arg> copy = arg;
        return copy;
    } else {
        return static_cast<Arg&&>(arg);
    }
}

}  // namespace detail

// No argument of build_at that comes by value holds a linear value.  An
// argument by an lvalue reference stays in the frame of the caller.
template <class... Args>
concept ArgumentsHoldNoLinearValue =
    ((std::is_lvalue_reference_v<Args> || ::foundation::linear::HoldsNoLinearValue<Args>) && ...);

namespace detail {

// Copies the elements of source into run from the position start, as the
// value door copy_window of an array does.  A source that does not fit gives
// LengthMismatch, and the function then writes nothing.  A View has no brand,
// so the source can be a View of run, and the copy is the one of two runs that
// can overlap (copy_run of foundation/core/MemoryRuns.h).  Complexity:
// O(source.size()).
template <class T, std::size_t N>
    requires CopyElement<T> && (N != dynamic_extent)
[[nodiscard]] CRUCIBLE_INLINE constexpr Result<Unit, LengthMismatch>
copy_into_window_(View<T, N> run, std::size_t start, View<T const> source) noexcept {
    if (start > N || source.size() > N - start) return err(LengthMismatch{});
    ::foundation::os::copy_run<::foundation::os::RunRelation::may_overlap>(
        first_of_(BaseLayerRead{}, run) + start, first_of_(BaseLayerRead{}, source), source.size());
    return Unit{};
}

}  // namespace detail

// The body of a keyed element door: it takes the element with no throw, its
// result borrows only from calls and fits a Record, and it passes the gates of a
// keyed frame body (KeyedFrameGates): it reaches no key of the brand, it
// holds no linear value by value, and it stores no borrow outside the door.
template <class Body, class T, class Brand>
concept KeyedElementBody = LentElement<T> && ::foundation::linear::LentNothrowCall<Body&&, T&>
                        && (std::is_void_v<detail::body_result_t<Body&&, T&>>
                            || (BorrowsOnlyFromCalls<detail::body_result_t<Body&&, T&>>
                                && RecordElement<std::remove_cv_t<detail::body_result_t<Body&&, T&>>>))
                        && KeyedFrameGates<Body, T, Brand>;

// A body of a keyed element door that reaches no key of the brand and holds
// a linear value by value: the linear twin of each keyed element door binds
// to it.
template <class Body, class T, class Brand>
concept KeyedLinearElementBody = LinearElementBody<Body, T> && ReachesNoLoanKey<Body, Brand>;

// A body of a keyed element door that reaches no key of the brand and stores
// a borrow outside the door: the store twin of each keyed element door binds
// to it.
template <class Body, class T, class Brand>
concept KeyedStoringElementBody = StoringElementBody<Body, T> && ReachesNoLoanKey<Body, Brand>;

// The read verbs of an owner of a run of elements of T: each verb has one
// definition here, and each owner takes the verbs as its public base.  Extent
// is the extent of the View of the run, and Bound is the largest count of
// elements that the owner can hold, dynamic_extent for no bound.  Verbs is the
// set that the row of the owner in the lend table names (ReadVerbSet).  The
// owner gives its run through its hidden friend read_run_(key, owner), whose
// key RunReadKey only this base builds.  Each verb reads that run with no call
// of view(), so the verbs of an owner type compile one function fewer.  An
// owner with get also gives its first live element through its hidden friend
// read_first_(key, owner), and get reads it with size() and builds no View,
// so a unit that only calls get compiles no View class for the owner.  view()
// gives the type of that run, a View or a TextView, by deduction.  The type of the run
// is no argument of the base: a walk of the parts of a class reads each
// template argument of a base, and a View there reads as a borrow.
// The base is empty and each code can build it, so the owner keeps its size,
// a plain owner stays plain, and an owner on the core stays a bare owner
// (is_free_empty_class_at and BareOwner of foundation/core/Owner.h).  It
// stands first in the base list of the owner.
//
// Each verb takes the owner through its explicit object parameter, so no verb
// casts this.  The parameter carries CRUCIBLE_LIFETIMEBOUND, and the deleted
// twin of each verb refuses a temporary owner and a const temporary owner,
// because each borrow of a temporary dangles at the end of the full
// expression.  The kind missing-twin of the rule lifetime-twin holds each twin.
//   view()              the View of the const elements.  It borrows the owner
//   begin(), end()      the loop `for (T const& element : owner)`
//   get(position)       the element at position as an Option of a Ref with the
//                       fresh brand of the call, or no value at or past the
//                       count: one compare.  The pack refuses each explicit
//                       argument, and the result type holds the brand in
//                       undeducible_brand_t
//   enumerate()         each element with its Index, in order, for an owner of
//                       a fixed count.  Each Ref of one call has the fresh
//                       brand of that call
//   reverse(), windows<Width>(), chunks<Width>()
//                       the iteration verbs of the View.  A Width past the
//                       bound of the owner is refused at compile time
// The element at a proven index of an owner of a fixed count is at(index) of
// FixedRunDoors below.  Complexity: O(1) for each verb.
template <class Owner, class T, std::size_t Extent, std::size_t Bound, ReadVerbSet Verbs>
class RunReadVerbs {
public:
    [[nodiscard]] constexpr auto view(this Owner const& self CRUCIBLE_LIFETIMEBOUND) noexcept {
        return read_run_(RunReadKey{}, self);
    }
    void view(this Owner const&& self) =
        delete("a view of a temporary owner points into elements that the full expression ends: name the owner first");

    [[nodiscard]] constexpr ViewCursor<T const> begin(this Owner const& self CRUCIBLE_LIFETIMEBOUND) noexcept
        requires(Verbs >= ReadVerbSet::view_and_loop)
    {
        return read_run_(RunReadKey{}, self).begin();
    }
    [[nodiscard]] constexpr typename ViewCursor<T const>::End end(this Owner const& self
                                                                  CRUCIBLE_LIFETIMEBOUND) noexcept
        requires(Verbs >= ReadVerbSet::view_and_loop)
    {
        return read_run_(RunReadKey{}, self).end();
    }
    void begin(this Owner const&& self)
        requires(Verbs >= ReadVerbSet::view_and_loop)
    = delete("a cursor of a temporary owner points into elements that the full expression ends: name the owner first");
    void end(this Owner const&& self)
        requires(Verbs >= ReadVerbSet::view_and_loop)
    = delete("a cursor of a temporary owner points into elements that the full expression ends: name the owner first");

    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0) && (Verbs == ReadVerbSet::all_verbs)
    [[nodiscard]] constexpr Option<Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>>
    get(this Owner const& self CRUCIBLE_LIFETIMEBOUND, std::size_t position) noexcept {
        return ArrayRefDoor::element_at_<Fresh>(read_first_(RunReadKey{}, self), self.size(), position);
    }
    void get(this Owner const&& self, std::size_t position)
        requires(Verbs == ReadVerbSet::all_verbs)
    = delete("an element of a temporary owner dangles at the end of the full expression: name the owner first");

    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0) && (Verbs == ReadVerbSet::all_verbs) && (Extent != dynamic_extent)
    [[nodiscard]] constexpr auto enumerate(this Owner const& self CRUCIBLE_LIFETIMEBOUND) noexcept {
        using Stage = detail::EnumerateStage<T const, Extent, Fresh, Extent>;
        return Walk<Stage>{ArrayRefDoor::enumerate_stage_<Fresh>(read_run_(RunReadKey{}, self))};
    }
    void enumerate(this Owner const&& self)
        requires(Verbs == ReadVerbSet::all_verbs) && (Extent != dynamic_extent)
    = delete("a loop over a temporary owner points into elements that the full expression ends: name the owner first");

    [[nodiscard]] constexpr auto reverse(this Owner const& self CRUCIBLE_LIFETIMEBOUND) noexcept
        requires(Verbs == ReadVerbSet::all_verbs)
    {
        return read_run_(RunReadKey{}, self).reverse();
    }
    void reverse(this Owner const&& self)
        requires(Verbs == ReadVerbSet::all_verbs)
    = delete("a loop over a temporary owner points into elements that the full expression ends: name the owner first");

    template <std::size_t Width>
        requires(Verbs == ReadVerbSet::all_verbs) && ViewExtent<T, Width> && (Width != dynamic_extent)
             && (Width <= Bound)
    [[nodiscard]] constexpr auto windows(this Owner const& self CRUCIBLE_LIFETIMEBOUND) noexcept {
        return read_run_(RunReadKey{}, self).template windows<Width>();
    }
    template <std::size_t Width>
        requires(Verbs == ReadVerbSet::all_verbs)
    void windows(this Owner const&& self) = delete(
        "a loop over a temporary owner points into elements that the full expression ends: name the owner first");

    template <std::size_t Width>
        requires(Verbs == ReadVerbSet::all_verbs) && ViewExtent<T, Width> && (Width != dynamic_extent)
             && (Width <= Bound)
    [[nodiscard]] constexpr auto chunks(this Owner const& self CRUCIBLE_LIFETIMEBOUND) noexcept {
        return read_run_(RunReadKey{}, self).template chunks<Width>();
    }
    template <std::size_t Width>
        requires(Verbs == ReadVerbSet::all_verbs)
    void chunks(this Owner const&& self) = delete(
        "a loop over a temporary owner points into elements that the full expression ends: name the owner first");
};

// The read at a proven index, the value doors and the element door of an
// owner of exactly N elements of T: a FixedArray, whose elements are inline,
// and a FixedHeapArray (foundation/core/FixedHeapArray.h), whose elements are
// in one heap block.  Each of the two takes the doors as its public base, so
// one definition serves the two.  at(index) indexes the first element of the
// View that view() of the owner gives.  The base is empty and each code can build it, so the owner
// keeps its size, and a plain owner stays plain (is_free_empty_class_at of
// foundation/core/Owner.h).  Each door takes the owner through its explicit
// object parameter, so no door casts this.  A door reads the owner through its
// hidden friends, with the key of the frame doors of this header: frame_run_
// gives the run, and frame_element_ gives one element.  The value doors and the
// element door are described at the head of this header and of
// foundation/core/FixedHeapArray.h.
template <class Owner, class T, std::size_t N>
class FixedRunDoors {
    // The run of the elements of the owner, which the doors of the run write.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr View<T, N> run_of_(Owner& self) noexcept {
        return frame_run_(ArrayFrameKeyDoor::key_(), self);
    }

    // The element at a proven index, which the doors of one element write.
    // The owner gives it in the form of its own storage, so a FixedArray
    // indexes its C array.  An index into the pointer of a View costs an
    // exchange two more register moves in Release.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr T& element_of_(Owner& self, Index<N> index) noexcept {
        return frame_element_(ArrayFrameKeyDoor::key_(), self, index);
    }

public:
    // The element at a proven index, for a read.  index<I>() converts to an
    // Index<N> when I < N, so a constant index needs no check either.  The
    // deleted twin refuses a temporary owner and a const temporary owner.
    // The read indexes the first element, as View::at does, with no call of
    // that member template, which each owner type would compile again.
    // Complexity: O(1).
    [[nodiscard]] constexpr T const& at(this Owner const& self CRUCIBLE_LIFETIMEBOUND, Index<N> index) noexcept {
        return first_of_(detail::BaseLayerRead{}, self.view())[index.raw()];
    }
    void at(this Owner const&& self, Index<N> index) =
        delete("an element of a temporary owner dangles at the end of the full expression: name the owner first");

    // The value doors of one element: the element at a proven index becomes
    // value.  Each door takes the value as an argument, so no code of the
    // caller runs while it writes.  set ends the old value, so the element is
    // one that a holder can drop.  exchange gives the old value back.  The
    // assignment of set runs on a live element, so code of the element that
    // reaches the array through a second name in the assignment finds each
    // element live, and a nested door writes a live element.  So set needs no
    // guard and asks no AssignRunsCode.  Only the end of the holder of the
    // array could end the element under its assignment, and that needs a
    // second name such as a static Box (the code of an element of
    // foundation/core/Owner.h).  Complexity: O(1), and the cost of the
    // assignment.
    constexpr void set(this Owner& self, Index<N> index, T const& value) noexcept
        requires std::is_nothrow_copy_assignable_v<T> && DroppablePayload<T>
    {
        element_of_(self, index) = value;
    }
    constexpr void set(this Owner& self, Index<N> index, T&& value) noexcept
        requires std::is_nothrow_move_assignable_v<T> && DroppablePayload<T>
    {
        element_of_(self, index) = static_cast<T&&>(value);
    }
    [[nodiscard]] constexpr T exchange(this Owner& self, Index<N> index, T value) noexcept
        requires std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T>
    {
        T held = static_cast<T&&>(element_of_(self, index));
        element_of_(self, index) = static_cast<T&&>(value);
        return held;
    }

    // The update door of one element: body gets a copy of the element at a
    // proven index, and then the door puts the copy in the place of the
    // element.  The door gives the result of body, which borrows only from calls.  No
    // reference of the door names the storage of the array while body runs, so
    // a second door of the array, through a helper or an alias, finds whole
    // elements, and the door takes no key.  A nested update or a nested set of
    // the same element loses its write when the door puts the copy back.  That
    // is a wrong value and no memory error, and no type can refuse it.  So a
    // build with the test oracles ends the process when the bytes of a
    // trivially copyable element change while body runs.  An element with no
    // assignment, such as one with a Monotonic part, ends, and the copy starts
    // in its place, so such a part moves only by its own steps in body.  The
    // end and the move of such an element are trivial (PutBackElement).
    // Complexity: O(1), and the cost of body, of one copy and of one move.
    template <class Body>
        requires UpdatableElement<T> && LentElement<T> && ::foundation::linear::LentCall<Body, T&>
              && BorrowsOnlyFromCalls<detail::body_result_t<Body, T&>> && FrameGates<Body>
    [[= ::foundation::linear::borrow_match{}]] constexpr auto
        update(this Owner& self, Index<N> index,
               Body&& body) noexcept(::foundation::linear::LentNothrowCall<Body, T&>) {
        ::foundation::core::admit_arm(self, body);
        ::foundation::linear::lend_kept(body);
        detail::UpdateFrame<T> frame{element_of_(self, index)};
        return frame.run(static_cast<Body&&>(body));
    }
    template <class Body>
        requires LinearElementBody<Body, T>
    void update(this Owner& self, Index<N> index, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires UpdatableElement<T> && StoringElementBody<Body, T>
    void update(this Owner& self, Index<N> index, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
        requires(!CopiedOutElement<T>) && ::foundation::linear::LentCall<Body, T&> && ArmsHoldNoLinearValue<Body>
    void update(this Owner& self, Index<N> index, Body&& body) = delete(
        "update gives the body a copy of the element and moves the copy back, so the element copies and moves with no "
        "throw: take an element that does not copy with exchange");
    template <class Body>
        requires CopiedOutElement<T> && (!PutBackElement<T>)
                  && ::foundation::linear::LentCall<Body, T&> && ArmsHoldNoLinearValue<Body>
    void update(this Owner& self, Index<N> index, Body&& body) = delete(
        "update of an element with no nothrow assignment ends the element in its slot and starts the copy there, so "
        "the move and the end of the element run no code: give the element a nothrow assignment, or hold the array "
        "in a holder Keyed (foundation/core/Keyed.h) and call with_element(index, body)");

    // The value doors of the run: fill, copy_from of a run of N elements, and
    // copy_window of a run that fits from start.  The two copies give the
    // array the values that the source held before the copy, also when the
    // source is a View of the same array.  Each door stands in line in its
    // caller, and a copy of at most 256 bytes whose count GCC knows does too.
    // Each other copy is one call after the test of the window.  Complexity:
    // O(N), and O(source.size()) for a window.
    //
    // Each door is a template over the kind of its element, so only a call
    // walks the parts of T for the kind (foundation/core/CopyElement.h).  A
    // plain member with a constraint would cost that walk for each array that
    // reflection reads, also for an array that no code copies.
    template <CopyKind Kind = copy_kind_v<T>>
        requires(Kind == CopyKind::byte_copy)
    CRUCIBLE_INLINE constexpr void fill(this Owner& self, T const& value) noexcept {
        ::foundation::core::fill(run_of_(self), value);
    }
    template <CopyKind Kind = copy_kind_v<T>>
        requires(Kind == CopyKind::byte_copy)
    CRUCIBLE_INLINE constexpr void copy_from(this Owner& self, View<T const, N> source) noexcept {
        ::foundation::core::copy(run_of_(self), source);
    }
    template <CopyKind Kind = copy_kind_v<T>>
        requires(Kind == CopyKind::byte_copy)
    [[nodiscard]] CRUCIBLE_INLINE constexpr Result<Unit, LengthMismatch>
    copy_window(this Owner& self, std::size_t start, View<T const> source) noexcept {
        return detail::copy_into_window_(run_of_(self), start, source);
    }

    // The first elements of source that fit from start, copied into the run
    // from start, and their count: the smaller of the count of source and of
    // the elements from start to the end.  The Ranged proves start below N, so
    // the elements from start are a window of the run, and the door has no
    // Result.  A View has no brand, so the source can be a View of this array,
    // and the copy is the one of copy_window.  Complexity: O(count).  Use it where a
    // source that does not fit has a meaning, and read the count.  Where a
    // test bounds the source, use copy_window with a check, so a defect of
    // that test stops the process and copies no short run.
    template <CopyKind Kind = copy_kind_v<T>>
        requires(Kind == CopyKind::byte_copy) && CopyElement<T>
    [[nodiscard]] CRUCIBLE_INLINE constexpr ElementCount
    copy_prefix_at(this Owner& self, Ranged<0, static_cast<std::int64_t>(N) - 1> start, View<T const> source) noexcept {
        std::size_t const at = start.raw();
        std::size_t const room = N - at;
        std::size_t const count = source.size() < room ? source.size() : room;
        ::foundation::os::copy_run<::foundation::os::RunRelation::may_overlap>(
            first_of_(detail::BaseLayerRead{}, run_of_(self)) + at, first_of_(detail::BaseLayerRead{}, source), count);
        return ElementCount{count};
    }

    // An element that the byte doors refuse binds to these overloads of the
    // value doors of the run, so the refusal gives its reason
    // (foundation/core/CopyElement.h).
    template <CopyKind Kind = copy_kind_v<T>>
        requires(Kind != CopyKind::byte_copy)
    void fill(this Owner& self, T const& value) = delete(CRUCIBLE_COPY_ELEMENT_REFUSAL);
    template <CopyKind Kind = copy_kind_v<T>>
        requires(Kind != CopyKind::byte_copy)
    void copy_from(this Owner& self, View<T const, N> source) = delete(CRUCIBLE_COPY_ELEMENT_REFUSAL);
    template <CopyKind Kind = copy_kind_v<T>>
        requires(Kind != CopyKind::byte_copy)
    void copy_window(this Owner& self, std::size_t start, View<T const> source) = delete(CRUCIBLE_COPY_ELEMENT_REFUSAL);
    template <CopyKind Kind = copy_kind_v<T>>
        requires(Kind != CopyKind::byte_copy)
    void copy_prefix_at(this Owner& self, Ranged<0, static_cast<std::int64_t>(N) - 1> start,
                        View<T const> source) = delete(CRUCIBLE_COPY_ELEMENT_REFUSAL);

    // The frame door of one element (the element door): body gets the
    // element at a proven index in place, for the time of the call, and the
    // door gives the result of body.  The result borrows only from calls, so no
    // reference to the element leaves the door.  The door gives that result
    // by value: a deduced auto type is never a reference, and it reads the
    // call of body with no trait.  A const array gives a const element.  An
    // array gives an element that body writes only when two threads can write
    // it at the same time, such as an Atomic: a second reference to it, through
    // another name of the array, is then correct.  Complexity: O(1), and the
    // cost of body.
    template <class Body>
        requires ::foundation::transfer::Synchronized<T> && LentElement<T> && ::foundation::linear::LentCall<Body, T&>
              && BorrowsOnlyFromCalls<detail::body_result_t<Body, T&>> && FrameGates<Body>
    [[= ::foundation::linear::borrow_match{}]] constexpr auto
        with_element(this Owner& self, Index<N> index,
                     Body&& body) noexcept(::foundation::linear::LentNothrowCall<Body, T&>) {
        return ::foundation::core::call_arm(self, static_cast<Body&&>(body), element_of_(self, index));
    }
    template <class Body>
        requires ::foundation::transfer::Synchronized<T> && LinearElementBody<Body, T>
    void with_element(this Owner& self, Index<N> index, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires ::foundation::transfer::Synchronized<T> && StoringElementBody<Body, T>
    void with_element(this Owner& self, Index<N> index, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
        requires(!::foundation::transfer::Synchronized<T>)
                 && ::foundation::linear::LentCall<Body, T&> && (!::foundation::linear::LentCall<Body, T const&>)
    void with_element(this Owner& self, Index<N> index, Body&& body) = delete(
        "an array with no key lends no element that a body writes, because another name of the array could lend the "
        "same element: call set, exchange or update(index, body), or hold the array in a holder Keyed "
        "(foundation/core/Keyed.h) and call with_element(index, body)");
    template <class Body>
        requires ::foundation::linear::LentCall<Body, T const&>
              && BorrowsOnlyFromCalls<detail::body_result_t<Body, T const&>> && FrameGates<Body>
    [[= ::foundation::linear::borrow_match{}]] constexpr auto
        with_element(this Owner const& self, Index<N> index,
                     Body&& body) noexcept(::foundation::linear::LentNothrowCall<Body, T const&>) {
        return ::foundation::core::call_arm(self, static_cast<Body&&>(body), self.at(index));
    }
    template <class Body>
        requires LinearElementBody<Body, T const>
    void with_element(this Owner const& self, Index<N> index, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires StoringElementBody<Body, T const>
    void with_element(this Owner const& self, Index<N> index, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
    void with_element(this Owner&& self, Index<N> index, Body&& body) =
        delete("a frame door of a temporary array lends an element that the full expression ends");
    template <class Body>
    void with_element(this Owner const&& self, Index<N> index, Body&& body) =
        delete("a frame door of a temporary array lends an element that the full expression ends");

    // The element door with arguments: body gets the element at a proven index
    // in place and then each argument with its value category,
    // body(element, static_cast<Args&&>(args)...).  An lvalue argument stays
    // with the caller, and the body gets a reference to it, such as the token
    // that a door of a synchronized element takes as its proof.  No argument is
    // a writer of an array of this type (GivesNoWriterOf of
    // foundation/core/DoorGates.h), and the door calls body exactly once.
    // Complexity: O(1), and the cost of body.
    template <class Body, class... Args>
        requires ::foundation::transfer::Synchronized<T> && (sizeof...(Args) > 0)
              && LentElement<T> && ::foundation::linear::LentCall<Body, T&, Args...>
              && BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body, T&, Args...>> && FrameGates<Body>
              && (GivesNoWriterOf<Args, Owner> && ...)
    [[= ::foundation::linear::borrow_match{}]] constexpr auto
        with_element(this Owner& self, Index<N> index, Body&& body,
                     Args&&... args) noexcept(::foundation::linear::LentNothrowCall<Body, T&, Args...>) {
        return ::foundation::core::call_arm(self, static_cast<Body&&>(body), element_of_(self, index),
                                            static_cast<Args&&>(args)...);
    }
    template <class Body, class... Args>
        requires ::foundation::transfer::Synchronized<T> && (sizeof...(Args) > 0)
                  && ::foundation::linear::LentCall<Body, T&, Args...> && FrameGates<Body>
                  && (!(GivesNoWriterOf<Args, Owner> && ...))
    void with_element(this Owner& self, Index<N> index, Body&& body,
                      Args&&... args) = delete(CRUCIBLE_ARGUMENT_WRITER_REFUSAL);
    template <class Body, class... Args>
        requires ::foundation::transfer::Synchronized<T> && (sizeof...(Args) > 0) && LinearBody<Body>
    void with_element(this Owner& self, Index<N> index, Body&& body,
                      Args&&... args) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // An array opens no frame of its own, so each body binds to these
    // overloads, and the refusal gives its reason.  They read no call of the
    // body, so a body with an error of its own binds to them too.
    template <class Body>
    void with_mut(this Owner& self, Body&& body) = delete(
        "an array with no key opens no frame, because another name of the array could open a second frame of the "
        "same run: call fill, copy_from or copy_window, build a FixedArray with build_fixed_array, or hold the array "
        "in a holder Keyed (foundation/core/Keyed.h) and call with_mut(body)");
    template <class Body>
    void with_mut(this Owner const& self, Body&& body) = delete(
        "a const array lends no writer of its elements: read them through view(), or take an array that is not const");
    template <class Body>
    void with_mut(this Owner&& self, Body&& body) =
        delete("a frame door of a temporary array lends elements that the full expression ends");
    template <class Body>
    void with_mut(this Owner const&& self, Body&& body) =
        delete("a frame door of a temporary array lends elements that the full expression ends");
};

template <class T, std::size_t N>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N>
// The two empty bases of the doors stand first.  GCC 16 gives
// std::has_unique_object_representations false for a class whose empty base
// comes after a base that holds bytes, and the doors of the byte image of a
// FixedArray of bytes read that trait.
class[[= equal_parts{}]] FixedArray final : public RunReadVerbs<FixedArray<T, N>, T, N, N, ReadVerbSet::all_verbs>,
                                            public FixedRunDoors<FixedArray<T, N>, T, N>,
                                            private detail::ArrayStorage<T, N> {
    using Storage = detail::ArrayStorage<T, N>;
    using Storage::elements_;

    // The read verbs view, the loop, get, enumerate and the iteration verbs
    // come from the base RunReadVerbs, and at from the base FixedRunDoors.
    using Reads = RunReadVerbs<FixedArray, T, N, N, ReadVerbSet::all_verbs>;

    // The View of the const elements, which view() of the base gives.  The
    // array holds its N elements in a C array, so the View comes through the
    // typed door of a C array, with no check and no test of a null pointer.  A
    // write takes a value door, or a door of a holder Keyed, so no two Views of
    // one array write the same elements.  Each call names N: GCC 16 deduces the
    // bound of an array of 2^34 - 1 bytes as the largest size_t.
    [[nodiscard]] friend constexpr View<T const, N> read_run_(RunReadKey const& /*key*/,
                                                              FixedArray const& array CRUCIBLE_LIFETIMEBOUND) noexcept {
        return detail::view_of_array_<T const, N>(array.elements_);
    }
    friend void read_run_(RunReadKey const& key, FixedArray const&& array) =
        delete("the run of a temporary array ends with the full expression: name the array first");

    // The first of the N elements, which get() of the base reads.
    [[nodiscard]] friend constexpr T const* read_first_(RunReadKey const& /*key*/,
                                                        FixedArray const& array CRUCIBLE_LIFETIMEBOUND) noexcept {
        return &array.elements_[0];
    }
    friend void read_first_(RunReadKey const& key, FixedArray const&& array) =
        delete("an element of a temporary array ends with the full expression: name the array first");

public:
    using element_type = T;

    // Each element value-initialized: an integer is zero.
    constexpr FixedArray() noexcept
        requires std::is_nothrow_default_constructible_v<T>
    = default;

    // The constructor of N elements.
    using Storage::Storage;

    [[nodiscard]] static constexpr std::size_t size() noexcept { return N; }

    // The run of the elements for a frame door of the base, such as the frame
    // door of a holder Keyed: a View that writes them.  The key of a frame
    // keeps each caller outside the base out, so only a frame door gives a View
    // that writes the elements of an array.
    [[nodiscard]] friend constexpr View<T, N> frame_run_(detail::FrameKey const& /*key*/, FixedArray& array) noexcept {
        return detail::view_of_array_<T, N>(array.elements_);
    }

    // The element at a proven index for a value door or the element door of
    // the base FixedRunDoors, with the key of a frame.  It indexes the C array
    // of the elements, so a read and a write of one element share no address
    // register.
    [[nodiscard]] friend constexpr T& frame_element_(detail::FrameKey const& /*key*/, FixedArray& array,
                                                     Index<N> index) noexcept {
        return array.elements_[index.raw()];
    }

    // The value doors set, exchange, update, fill, copy_from and copy_window,
    // the element door with_element, and the refused frame door with_mut come
    // from the base FixedRunDoors.
    //
    // The value door of two arrays: this array and other exchange the two
    // elements at each index, through swap of foundation/core/Values.h, from
    // the first index.  The elements of a FixedArray are inline, so no
    // exchange of two pointers moves them, and the door moves each element.
    // It holds one element of temporary storage, where swap of Values.h on
    // the two arrays moves each whole array through a temporary array.  The
    // same array two times is no change: one compare of two addresses, so no
    // element moves into itself.  An element that does not move has no swap
    // (Exchangeable).  Complexity: O(N), three moves for each element.
    constexpr void swap(FixedArray& other) & noexcept
        requires Exchangeable<T>
    {
        if (__builtin_addressof(other) == this) return;
        for (std::size_t position = 0; position < N; ++position) {
            ::foundation::core::swap(elements_[position], other.elements_[position]);
        }
    }

    // The value door of one element: the element at a proven index becomes
    // the value that fn(args...) gives, built in its place, and the door
    // gives nothing.  The value builds the new element in the storage of the
    // old one, which the trivial destructor of T ends with no call, so no
    // byte of the element copies or moves.  The new element takes its
    // storage while fn runs, so fn must reach no element of the array, and
    // the shape of the door holds that: fn holds no state (StatelessMake), so
    // each value that it reads is an argument, and no argument names the
    // array or an element of it, at each depth that it holds by value, as a
    // reference to an owner of the array does (ArgumentsReachNoArrayPart).  A
    // value of the element type is a copy, so it passes, and so does a const
    // reference to an element, such as array.at(index) of the same slot or of
    // another one: fn reads it before the slot changes, as the next paragraph
    // tells.  A writable reference to an element stays refused.  The door lends no
    // borrow of the array, so it has no store check.  The walk opens no class
    // behind a pointer of a part, so an argument of a class of another
    // library, such as a tensor of PyTorch, passes.  The routes to the array
    // that the door does not see: an object of static storage, an xvalue of a
    // writable holder of the array, such as std::move(holder), and an owner of
    // the array behind a pointer, a reference member or a borrow that a part of
    // an argument holds, such as a class with a Ref to the owner of the array.
    // T has a trivial destructor.  An argument by value holds no linear value.
    //
    // An element of at most 16 bytes with a trivial move (BuiltBesideItsSlot) goes
    // into the slot after fn returned, so fn reads each argument, and a part of the
    // old element that an argument names, before the slot changes.  A larger
    // element, and one whose move is not trivial, takes the slot while fn runs.  So
    // the door reads each argument that comes by a const reference of the element
    // type or of the type of a part of the element, such as array.at(index) or
    // array.at(index).value, into a value of its frame first, and fn reads that
    // value (ReadBeforeBuild).  An argument of such a type that does not copy as its
    // bytes is refused, and so is an element that can borrow the value
    // (BorrowsNoReadArgument).  A fn that reads the same element
    // of a static array then reads a value with old parts and new parts.  The read
    // stays in the storage of the array, and no element ends there, so the harm is a
    // value and not memory.  Complexity: O(1), and the cost of fn.
    template <class Fn, class... Args>
        requires MakesElementInPlace<Fn, T, Args...> && StatelessMake<Fn> && ArmsHoldNoLinearValue<Fn>
              && ArgumentsReachNoArrayPart<FixedArray, Args...> && ArgumentsHoldNoLinearValue<Args...>
              && ArgumentsReadBeforeBuild<T, Args...> && (LentArgument<Args> && ...)
              && BorrowsNoRvalueArgument<T, Args...> && BorrowsNoReadArgument<T, Args...>
    void build_at(Index<N> index, Fn&& fn, Args&&... args) & noexcept {
        // GCC reads an array of one element at the end of a class as an array
        // of one byte, and its check of a placement new then refuses the
        // build.  The address through __builtin_launder is the same address,
        // and the check reads no array there.
        void* const slot = __builtin_launder(&elements_[index.raw()]);
        if constexpr (BuiltBesideItsSlot<T>) {
            T made = detail::call_with_arguments_(fn, static_cast<Args&&>(args)...);
            ::new(slot) T(static_cast<T&&>(made));
        } else {
            // Each copy of read_before_build_ exists before the call below
            // starts, so the new element takes its slot after each read.
            [slot, &fn]<class... Held>(Held&&... held) noexcept {
                ::new(slot) T(detail::call_with_arguments_(fn, static_cast<Args&&>(held)...));
            }(detail::read_before_build_<T, Args>(static_cast<Args&&>(args))...);
        }
    }
    template <class Fn, class... Args>
        requires MakesElementInPlace<Fn, T, Args...> && (!StatelessMake<Fn>)
    void build_at(Index<N> index, Fn&& fn, Args&&... args) & = delete(
        "the function of build_at holds no state, so the door sees each value that it reads: give a function or a "
        "lambda with no capture, and give each value that it reads as an argument of build_at");
    template <class Fn, class... Args>
        requires MakesElementInPlace<Fn, T, Args...> && StatelessMake<Fn>
                  && (!ArgumentsReachNoArrayPart<FixedArray, Args...>)
    void build_at(Index<N> index, Fn&& fn, Args&&... args) & = delete(
        "an argument of build_at names the array or an element of it, or holds a reference, a pointer or a borrow of "
        "one of them: the new element takes the storage of the old one while the function runs, so give the function "
        "the value that it reads, such as a copy of the element, and not a name of the array");
    template <class Fn, class... Args>
        requires MakesElementInPlace<Fn, T, Args...> && StatelessMake<Fn>
                  && ArgumentsReachNoArrayPart<FixedArray, Args...> && (!ArgumentsHoldNoLinearValue<Args...>)
    void build_at(Index<N> index, Fn&& fn, Args&&... args) & = delete(
        "an argument of build_at holds a linear value, and the door gives it to one call that need not consume it: "
        "keep the linear value a local of the caller, and give the function a reference to it");
    template <class Fn, class... Args>
        requires MakesElementInPlace<Fn, T, Args...> && StatelessMake<Fn>
                  && ArgumentsReachNoArrayPart<FixedArray, Args...> && ArgumentsHoldNoLinearValue<Args...>
                  && (!ArgumentsReadBeforeBuild<T, Args...>)
    void build_at(Index<N> index, Fn&& fn, Args&&... args) & = delete(
        "an argument of build_at is a const reference of the element type or of the type of a part of it, so it can "
        "name the old element, and its copy is no copy of bytes: the element takes its slot while the function runs, so "
        "give the function a copy of the value that it reads");
    template <class Fn, class... Args>
        requires MakesElementInPlace<Fn, T, Args...> && StatelessMake<Fn>
                  && ArgumentsReachNoArrayPart<FixedArray, Args...> && ArgumentsHoldNoLinearValue<Args...>
                  && ArgumentsReadBeforeBuild<T, Args...> && (!(LentArgument<Args> && ...))
    void build_at(Index<N> index, Fn&& fn, Args&&... args) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Fn, class... Args>
        requires MakesElementInPlace<Fn, T, Args...> && StatelessMake<Fn>
                  && ArgumentsReachNoArrayPart<FixedArray, Args...> && ArgumentsHoldNoLinearValue<Args...>
                  && ArgumentsReadBeforeBuild<T, Args...> && (LentArgument<Args> && ...)
                  && (!BorrowsNoRvalueArgument<T, Args...>)
    void build_at(Index<N> index, Fn&& fn, Args&&... args) & = delete(CRUCIBLE_RVALUE_ARGUMENT_RESULT_REFUSAL);
    template <class Fn, class... Args>
        requires MakesElementInPlace<Fn, T, Args...> && StatelessMake<Fn>
                  && ArgumentsReachNoArrayPart<FixedArray, Args...> && ArgumentsHoldNoLinearValue<Args...>
                  && ArgumentsReadBeforeBuild<T, Args...> && (LentArgument<Args> && ...)
                  && BorrowsNoRvalueArgument<T, Args...> && (!BorrowsNoReadArgument<T, Args...>)
    void build_at(Index<N> index, Fn&& fn, Args&&... args) & = delete(
        "an argument of build_at is a const reference of the element type or of the type of a part of it, so the door "
        "gives the function a copy in its frame, and the element can borrow that copy, which ends with the call: give "
        "the function a Ref of the object that the element names");
    template <class Fn, class... Args>
        requires MakesElementInPlace<Fn, T, Args...>
    void build_at(Index<N> index, Fn&& fn,
                  Args&&... args) const& = delete("a const FixedArray has no writer of its elements");
    template <class Fn, class... Args>
        requires MakesElementInPlace<Fn, T, Args...>
    void build_at(Index<N> index, Fn&& fn, Args&&... args) && =
        delete("a temporary FixedArray ends at the end of the full expression, so a write of it has no reader");

    // Each index of the array, in order: the loop
    // `for (Index<N> index : array.indices())`.
    [[nodiscard]] static constexpr IndexRange<N> indices() noexcept { return IndexRange<N>{}; }

    // Two arrays are equal when each element equals the element at the same
    // position of the other array, and they order as the first pair of
    // elements that differ.  equal and order of the Protocol family compare
    // the elements, so a float element compares by its bits.
    [[nodiscard]] friend constexpr bool operator==(FixedArray const& left, FixedArray const& right) noexcept
        requires Equatable<T>
    {
        return ::foundation::core::equal(left.view(), right.view());
    }
    [[nodiscard]] friend constexpr std::strong_ordering operator<=>(FixedArray const& left,
                                                                    FixedArray const& right) noexcept
        requires Orderable<T>
    {
        // Two arrays of one type hold one count, so the order is the order of
        // the C arrays, with no compare of the counts.
        return ::foundation::core::order(left.elements_, right.elements_);
    }
};

// The build door (the build door): a new array of N value-initialized
// elements.  body gets the ViewMut<T, Fresh, N> of the elements, with the
// scope brand of the call, and the door gives the array: alone for a body
// that gives void, and after the result in a Record for each other body.  The
// array is a local of the door until the door gives it, so no name of it is
// in the scope of the caller, and its frame needs no LoanKey.  The compiler
// builds a result of the array alone in the object that the call
// initializes.  So the gate BuildsUnnamedArray refuses a body that could write
// that object.  The other gates are those of each frame body.  The pack
// refuses each explicit argument after N, so no caller names the brand.
// Complexity: O(N) for the value-initialization, and the cost of body.
template <class T, std::size_t N, class... Refused, class Body, ::foundation::brand::IsBrand Fresh>
    requires NamesNoArgument<Refused...> && BuildsFixedArray<Body, T, N, Fresh>
[[nodiscard]] constexpr scope_result_t<Fresh, detail::built_array_return_t<Body, T, N, Fresh>>
build_fixed_array(Body&& body) noexcept {
    FixedArray<T, N> held{};
    View<T, N> const run = frame_run_(ArrayFrameKeyDoor::key_(), held);
    if constexpr (std::is_void_v<detail::body_result_t<Body&&, ViewMut<T, Fresh, N>>>) {
        ::foundation::linear::call_lent(static_cast<Body&&>(body),
                                        ViewMut<T, Fresh, N>{ArrayFrameKeyDoor::key_(), run});
        return held;
    } else {
        return detail::give_run_back_<Fresh>(ArrayFrameKeyDoor::key_(), static_cast<FixedArray<T, N>&&>(held), run,
                                             static_cast<Body&&>(body));
    }
}

// A body that is no frame callable (the refused twin, FrameBody of
// foundation/core/Region.h), a body that holds a linear value, a body that
// stores a borrow outside the frame, and a body that could write the object
// that the array initializes bind to these overloads, so each refusal gives its
// reason.
template <class T, std::size_t N, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...> && BuildGates<Body, T, N>
void build_fixed_array(Body&& body) = delete(CRUCIBLE_FRAME_BODY_REFUSAL);
template <class T, std::size_t N, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && BuildableElement<T, N> && LinearFrameBody<Body, T, Fresh, N>
void build_fixed_array(Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class T, std::size_t N, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && BuildableElement<T, N> && StoringFrameBody<Body, T, Fresh, N>
void build_fixed_array(Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
template <class T, std::size_t N, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && BuildableElement<T, N> && FrameGates<Body> && (!BuildsUnnamedArray<Body, T, N>)
void build_fixed_array(Body&& body) = delete(
    "a body of build_fixed_array reaches a place that is not const of the type of the array that it builds, or names "
    "such a place in the type of a function or of a member pointer, or reaches an array of a class behind a "
    "reference or a pointer, which the gate does not read, so it could write the object that the array initializes: "
    "capture only the part that the body reads, by value or by a const reference");

namespace detail {

// The maker of a FixedArray from an array of the same elements, which
// FixedArrayOwner holds as its base.  It builds each element from the element
// at its position, so the optimizer reads each element alone, and an element
// that no code reads costs no copy.  An array of more than
// max_listed_array_count elements has no such maker.
template <class T, std::size_t N, class Positions = std::make_index_sequence<(N <= max_listed_array_count) ? N : 0>>
struct CopiedArrayMaker_;
template <class T, std::size_t N, std::size_t... Positions>
struct CopiedArrayMaker_<T, N, std::index_sequence<Positions...>> {
    [[nodiscard]] constexpr FixedArray<T, N> operator()(MintedBrand<Unkeyed> /*proof*/,
                                                        FixedArray<T, N> const& values) const noexcept
        requires(sizeof...(Positions) == N) && std::is_nothrow_copy_constructible_v<T>
    {
        return FixedArray<T, N>(values.at(index<Positions>())...);
    }
};

}  // namespace detail

// The maker of the FixedArray of a holder Keyed (foundation/core/Keyed.h).
// Each element is value-initialized, or it is a copy of the element of an
// array of the same type with at most max_listed_array_count elements:
//   auto holder = mint_keyed(fixed_array_owner<T, N>);
//   Keyed<FixedArray<T, N>, Brand> holder{fixed_array_owner<T, N>, values};
// The maker takes the proof of Unkeyed (MintedBrand of
// foundation/core/KeyedMint.h), which only a holder gives, so it builds an
// array only for a holder.  The array comes back as a prvalue, so the holder
// builds it in place, beside its one key, and no element moves.
// Complexity: O(N) for the initialization.
template <class T, std::size_t N>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N>
struct FixedArrayOwner final : detail::CopiedArrayMaker_<T, N> {
    using detail::CopiedArrayMaker_<T, N>::operator();

    [[nodiscard]] constexpr FixedArray<T, N> operator()(MintedBrand<Unkeyed> /*proof*/) const noexcept
        requires std::is_nothrow_default_constructible_v<T>
    {
        return FixedArray<T, N>{};
    }
};

template <class T, std::size_t N>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N>
inline constexpr FixedArrayOwner<T, N> fixed_array_owner{};

// HeapArray

namespace detail {

// The count of the slots of the storage of count elements of T.  count is above
// zero.  The count states its bound to the optimizer (HeapCount::raw), and the
// caller has tested it for zero, so the check folds away, and the layout of the
// take comes with no test.  The function is not forced inline, so a build with no
// optimization keeps one body for each element type.  Complexity: O(1).
template <class T, std::size_t Align>
[[nodiscard]] constexpr auto heap_array_slots_(HeapCount<T, Align> count) noexcept {
    return ::foundation::alloc::SlotCount<T, Align>::check(count.raw())
        .expect("a count above zero of the elements of a HeapArray is a slot count");
}

// Ends each of the count elements of a HeapArray or of a MaskedArray at first,
// from the last.  first is not null, and count is above zero.  Complexity:
// O(count), and nothing for an element whose end is trivial.
template <class T>
constexpr void end_array_elements_(T* first, std::size_t count) noexcept {
    if constexpr (!std::is_trivially_destructible_v<T>) {
        for (std::size_t position = count; position != 0; --position) {
            first[position - 1].~T();
        }
    }
}

namespace owner {

// The fields of a HeapArray: the first element and the count, or null and
// zero when it holds no storage.  Each door that writes a state that holds
// storage takes the count from a HeapCount<T, Align>, so the count is a count
// of a layout.  The state keeps the raw word of that count: an owner state is
// trivially copyable (OwnerState of foundation/core/Owner.h), and the byte
// seal of a HeapCount gives it an assignment that is not trivial.
template <class T, std::size_t Align, StoragePlace Place>
struct HeapArrayState {
    using owner_state_mark = OwnerStateMark;
    // The storage of a HeapArray: the take of its mints and the give of its end
    // read these facts (the facts of foundation/core/Storage.h).
    using facts = BoundedCount<T, Align, Place>;
    [[nodiscard]] static consteval ElementCount slots_for(ElementCount rows) noexcept { return rows; }

    T* first = nullptr;
    std::size_t count = 0;

    [[nodiscard]] static constexpr HeapArrayState emptied(HeapArrayState const& /*state*/) noexcept {
        return HeapArrayState{};
    }

    // The block of a HeapArray (the blocks of an owner of
    // foundation/core/Storage.h).  Storage holds at least one element, so the
    // count of a state that holds storage is above zero.
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(HeapArrayState const& state) noexcept {
        return HeldBlock<facts>{state.first, ElementCount{state.count}};
    }
    [[nodiscard]] static constexpr HeapArrayState with_block(HeapArrayState const& /*state*/,
                                                             HeldBlock<facts> block) noexcept {
        return HeapArrayState{block.first, block.count.raw()};
    }
    static constexpr void end_elements(HeapArrayState const& state) noexcept {
        end_array_elements_(state.first, state.count);
    }
};

// The fields of a MaskedArray: the first element and the mask of a key, or
// null and zero when it holds no storage.  The count of the elements is the
// mask and one for an array that holds storage, and zero for an empty one,
// so the array keeps no count.
template <class T, std::size_t Align, StoragePlace Place>
struct MaskedArrayState {
    using owner_state_mark = OwnerStateMark;
    // The storage of a MaskedArray, as for a HeapArray.
    using facts = BoundedCount<T, Align, Place>;
    // The slots are a power of two.
    [[nodiscard]] static consteval ElementCount slots_for(ElementCount rows) noexcept {
        return ElementCount{bit_ceil(rows.raw()).expect("a masked array holds fewer than 2^63 elements")};
    }

    T* first = nullptr;
    std::size_t mask = 0;

    [[nodiscard]] static constexpr MaskedArrayState emptied(MaskedArrayState const& /*state*/) noexcept {
        return MaskedArrayState{};
    }

    // The emptied state, and only it, holds no storage, because each mint
    // allocates storage for a count of at least one (the emptied niche of
    // foundation/core/Owner.h).
    [[nodiscard]] static constexpr bool is_emptied(MaskedArrayState const& state) noexcept {
        return state.first == nullptr;
    }

    // The count of the elements of state: one add and one test, with no
    // branch.
    [[nodiscard]] static constexpr std::size_t count_of(MaskedArrayState const& state) noexcept {
        return state.mask + std::size_t{state.first != nullptr};
    }

    // The block of a MaskedArray.  The reader of a block tests the first element,
    // so the count of an emptied state stands for nothing.  The count of a block is
    // a power of two, so its mask is the count less one.
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(MaskedArrayState const& state) noexcept {
        return HeldBlock<facts>{state.first, ElementCount{state.mask + 1}};
    }
    [[nodiscard]] static constexpr MaskedArrayState with_block(MaskedArrayState const& /*state*/,
                                                               HeldBlock<facts> block) noexcept {
        return MaskedArrayState{block.first, block.count.raw() - 1};
    }
    static constexpr void end_elements(MaskedArrayState const& state) noexcept {
        end_array_elements_(state.first, state.mask + 1);
    }
};

}  // namespace owner

// The door of the mints of a HeapArray and of mint_masked_array, and the key
// of the constructors of a HeapArray, a MaskedArray and a WriteLease.
// HeapArrayDoor is the one friend of the key, and only the mints call the
// door.  The door and the key hold no template, so no explicit
// specialization of a template reaches the key.  A constructor of an array
// that takes the key allocates the storage and builds each element itself.
// So a use of namespace detail outside the base gets only an array of new
// storage, with no allocation capability at its call site.
struct HeapArrayDoor;

class [[nodiscard]] HeapArrayKey final {
    friend struct HeapArrayDoor;

    constexpr HeapArrayKey() noexcept {}
    constexpr HeapArrayKey(HeapArrayKey const&) noexcept {}

public:
    HeapArrayKey& operator=(HeapArrayKey const&) = delete("a key of a HeapArray lives for one construction");
};

struct HeapArrayDoor {
    [[nodiscard]] static constexpr HeapArrayKey key() noexcept { return HeapArrayKey{}; }
};

// The tags of the keyed constructors of a HeapArray, one for each mint
// after mint_heap_array.
struct BuildEachTag final {};
struct CopyTag final {};
struct ZeroTag final {};
struct WriteTag final {};

// The storage of count elements of T at the alignment Align, from the storage
// door.  count is above zero, and its type bounds its bytes, so the layout takes
// no test.  The bytes hold no value.
template <class T, std::size_t Align, StoragePlace Place>
[[nodiscard]] CRUCIBLE_INLINE T* allocate_heap_elements_(PlaceRight<Place> const& right,
                                                         HeapCount<T, Align> count) noexcept {
    return take_storage_<BoundedCount<T, Align, Place>>(right, heap_array_slots_<T, Align>(count));
}

}  // namespace detail

template <class T, std::size_t Align, StoragePlace Place = Alloc>
class FreshHeapElements;

namespace detail {

template <class T, std::size_t Align, StoragePlace Place>
[[nodiscard]] CRUCIBLE_INLINE FreshHeapElements<T, Align, Place>
fresh_heap_elements_(PlaceRight<Place> const& right, HeapCount<T, Align> count) noexcept;

// A Result of a FreshHeapElements names a complete FreshHeapElements, so the
// try door deduces its return type, and the friend of the class names it with
// no Result.
template <class T, std::size_t Align, StoragePlace Place>
[[nodiscard]] CRUCIBLE_INLINE auto try_fresh_heap_elements_(PlaceRight<Place> const& right,
                                                            ElementCount count) noexcept;

}  // namespace detail

// The storage of count elements of T at the alignment Align, new from the
// allocation door, before an element lives in it (the fresh storage).  A
// count of zero holds no storage.  The token keeps the HeapCount of its
// storage, so each array that takes the storage takes a count of a layout.
// The keyed constructors of a HeapArray take one in place of a count, so the
// plain mint and the try mint share one loop of each constructor.  Only
// detail::fresh_heap_elements_ and detail::try_fresh_heap_elements_ make one,
// so a constructor gets only new storage of the allocation door, and no raw
// pointer.  A move empties the source, and the copy is deleted, so two arrays
// never get the same storage, also through a name that a move left.  The
// witness row of the class in utils/rule-table.txt holds the refusal of a
// forger.  An explicit specialization of one of the two friend templates
// outside this file could make one over a foreign pointer: the rule
// specialization-home refuses it in each build.
//
// Storage that no array took goes back to the allocation door at the end of
// the token, so a token that a path drops leaks nothing.  A keyed constructor
// takes the storage with the private take_storage(), which empties the token,
// so no public member hands out the address.  The door of the columns of
// foundation/core/Columns.h takes the storage of each column of a
// HeapColumns the same way, and it gives the storage to the array of the
// column after the mint built each element of the column.
//
// The token states owns_its_storage{} of foundation/core/Owner.h: its pointer
// names the storage that it took from the allocation door, and the token gives
// that storage back at its end or to the one array that takes it.  So the
// token holds no borrow of a caller, and it holds a borrow only through its
// element type (HoldsNoBorrow and the walk of the borrow of view-escape).
template <class T, std::size_t Align, StoragePlace Place>
class [[nodiscard]][[= owns_its_storage{}]] FreshHeapElements final {
    using State = detail::owner::HeapArrayState<T, Align, Place>;

    T* first_ = nullptr;
    HeapCount<T, Align> count_ = HeapCount<T, Align>::template constant<0>();

    constexpr FreshHeapElements(T* first, HeapCount<T, Align> count) noexcept : first_{first}, count_{count} {}

    friend FreshHeapElements detail::fresh_heap_elements_<T, Align, Place>(detail::PlaceRight<Place> const& right,
                                                                           HeapCount<T, Align> count) noexcept;
    friend auto detail::try_fresh_heap_elements_<T, Align, Place>(detail::PlaceRight<Place> const& right,
                                                                  ElementCount count) noexcept;

    // Gives the first element of the storage to the array that takes it, and
    // empties this token, so its end gives nothing back.  Null for a count of
    // zero.  Only the keyed constructors of the HeapArray of the same shape
    // and the door of the columns call it.  The member takes the token as an
    // rvalue, because the call consumes it: the storage then belongs to the
    // array, and the rule view-escape reads the token as moved, and not as an
    // owner that the pointer names.  The MaskedArray of the same shape takes the
    // storage of its try mint so.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE constexpr T* take_storage() && noexcept {
        T* const taken = first_;
        first_ = nullptr;
        return taken;
    }

    friend class HeapArray<T, Place, Align>;
    friend class MaskedArray<T, Place, Align>;
    friend class ColumnsFrameKeyDoor;

public:
    CRUCIBLE_INLINE constexpr FreshHeapElements(FreshHeapElements&& other) noexcept
        : first_{other.first_}, count_{other.count_} {
        other.first_ = nullptr;
        other.count_ = HeapCount<T, Align>::template constant<0>();
    }
    FreshHeapElements(FreshHeapElements const&) =
        delete("fresh storage goes to one array: a copy would give it to two");
    FreshHeapElements& operator=(FreshHeapElements const&) = delete("fresh storage goes to one array");
    FreshHeapElements& operator=(FreshHeapElements&&) = delete("fresh storage goes to one array");

    // Gives storage that no array took back, as the block of the array that would
    // have taken it.  No element lives in such storage, so none ends.
    CRUCIBLE_INLINE ~FreshHeapElements() { detail::OwnerBlocks::give_blocks(State{first_, count_.raw()}); }

    // The count of the elements.  Its read states the bound of a layout
    // (HeapCount::raw), so the loop of a constructor knows the bound.
    [[nodiscard]] CRUCIBLE_INLINE constexpr HeapCount<T, Align> count() const noexcept { return count_; }
};

namespace detail {

// The fresh storage of count elements of T at the alignment Align, from the
// allocation door, or no storage for a count of zero.  The bytes hold no
// value.  The count states its bound, so the layout takes no test, and GCC
// bounds the loop of the constructor that writes the storage also when the
// layout is a call.
template <class T, std::size_t Align, StoragePlace Place>
CRUCIBLE_INLINE FreshHeapElements<T, Align, Place> fresh_heap_elements_(PlaceRight<Place> const& right,
                                                                        HeapCount<T, Align> count) noexcept {
    if (count.raw() == 0) {
        return FreshHeapElements<T, Align, Place>{nullptr, count};
    }
    return FreshHeapElements<T, Align, Place>{allocate_heap_elements_<T, Align, Place>(right, count), count};
}

// The fresh storage of count elements of T at the alignment Align from the
// door of the allocation door that can fail, or the reason that it gives none
// (the fallible doors of foundation/alloc/Layout.h).  A count of zero gives
// no storage and no error.  A count past the most objects of a layout of T at
// the alignment is no HeapCount, so it gives layout_too_large before the
// layout, and no such count ends the process.  Complexity: O(1), and one
// allocation.
template <class T, std::size_t Align, StoragePlace Place>
CRUCIBLE_INLINE auto try_fresh_heap_elements_(PlaceRight<Place> const& right, ElementCount count) noexcept {
    using Fresh = FreshHeapElements<T, Align, Place>;
    using Taken = Result<Fresh, ::foundation::alloc::AllocError>;
    Option<HeapCount<T, Align>> counted = HeapCount<T, Align>::check(count.raw());
    if (counted.is_none()) [[unlikely]] {
        return Taken{err(::foundation::alloc::AllocError::layout_too_large)};
    }
    HeapCount<T, Align> const elements = std::move(counted).expect("the test above found a count of a layout");
    if (elements.raw() == 0) {
        return Taken{Fresh{nullptr, elements}};
    }
    using Facts = BoundedCount<T, Align, Place>;
    StorageTake<Facts> taken = try_take_storage_<Facts>(right, heap_array_slots_<T, Align>(elements));
    if (taken.is_err()) [[unlikely]] {
        return Taken{err(taken.err().value_or(::foundation::alloc::AllocError::out_of_memory))};
    }
    return Taken{Fresh{std::move(taken).expect("a take with no error holds storage"), elements}};
}

// The fatal exit of an exchange whose element put a value into the array while
// the array held no storage.
[[noreturn]] CRUCIBLE_COLD inline void report_heap_array_changed_() noexcept {
    fatal("the code of an element changed a HeapArray while an exchange moved an element");
}

// The fatal exit of an exchange of a MaskedArray whose element put a value
// into the array while the array held no storage.
[[noreturn]] CRUCIBLE_COLD inline void report_masked_array_changed_() noexcept {
    fatal("the code of an element changed a MaskedArray while an exchange moved an element");
}

// The fatal exit of an update of a HeapArray at a position at or past its
// count: before the body, or after a body that made the array shorter through
// a second name of the array.
[[noreturn]] CRUCIBLE_COLD inline void report_heap_update_past_count_(std::size_t position,
                                                                      std::size_t count) noexcept {
    fatal("an update at the position {} of a HeapArray of {} elements", position, count);
}

// The fatal exit of an exchange or a set of a HeapArray at a position at or
// past its count.  The text is built here, out of the line of the door, so a
// door that inlines into a loop builds no text and takes no stack guard.  The
// exit reads the count of the array itself, so the door compares the
// position with the count in memory and keeps no count in a register for it.
// The array comes first, so a member door passes this and the position in
// the registers that hold them.  noipa keeps GCC from a clone that takes the
// count in place of the array (a scalar replacement), which would bring the
// count back into a register of the door.
template <class Array>
[[noreturn, gnu::noipa]] CRUCIBLE_COLD inline void report_heap_exchange_past_count_(Array const& array,
                                                                                    std::size_t position) noexcept {
    fatal("an exchange at the position {} of a HeapArray of {} elements", position, array.size());
}

// The frame of one call of update of an owner of heap storage (a HeapArray or
// a MaskedArray): the copy of the element and the place of the element.  The
// body gets the copy, so no reference into the storage lives while it runs.
// The body can reach the owner through a second name and replace its storage.
// So the destructor finds the slot again through the owner (its private
// slot_of_update_, which names this frame as a friend), and puts the copy back
// there.  The result of the body exists before the destructor runs.  The copy
// and the put-back run no code of the element (HeapUpdatableElement), so no
// code reaches the owner while the frame names a slot of it.
template <class T, class Owner, class Place>
    requires HeapUpdatableElement<T>
class HeapUpdateFrame final {
    Owner& owner_;
    Place place_;
    T held_;
    [[no_unique_address]] LostUpdateCell<T> oracle_;

public:
    constexpr HeapUpdateFrame(Owner& owner, Place place, T const& slot) noexcept
        : owner_{owner}, place_{place}, held_(slot), oracle_{slot} {
        detail::copy_entry_bytes_(oracle_, slot);
    }
    HeapUpdateFrame(HeapUpdateFrame const&) = delete("the frame of update puts its copy back one time");
    HeapUpdateFrame& operator=(HeapUpdateFrame const&) = delete("the frame of update puts its copy back one time");
    // An element with no assignment ends, and the copy starts in its place.
    // Its end and its move are trivial (PutBackElement), so no code of the
    // element runs while the slot holds no element.
    constexpr ~HeapUpdateFrame() {
        T& slot = owner_.slot_of_update_(place_);
        static constexpr Site here{};
        detail::require_unwritten_(oracle_, slot, here);
        if constexpr (std::is_nothrow_move_assignable_v<T>) {
            slot = static_cast<T&&>(held_);
        } else {
            slot.~T();
            ::new(static_cast<void*>(__builtin_launder(__builtin_addressof(slot)))) T(static_cast<T&&>(held_));
        }
    }
    // The call of the body with the copy.  It gives the result of the body.
    template <class Body>
    constexpr auto run(Body&& body) & noexcept(::foundation::linear::LentNothrowCall<Body, T&>) {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), held_);
    }
};

// Ends the moved-from element of a slot of an owner of heap storage, and
// starts value in its place.  The exchange of an element whose move and end
// run no code of a caller (MoveRunsCode) calls it, so no code reaches the
// owner between the end and the start.  Complexity: O(1).
template <class T>
CRUCIBLE_INLINE constexpr void restart_moved_slot_(T* slot, T&& value) noexcept {
    slot->~T();
    ::new(static_cast<void*>(__builtin_launder(slot))) T(static_cast<T&&>(value));
}

// The body of the exchange of one slot of an owner of heap storage (a
// HeapArray or a MaskedArray).  The slot is a parameter: its index in the
// storage of the owner, which the door of the owner tested or masked.  The
// owner names this class as a friend, and it gives the private static member
// report_changed_(), the fatal exit of an exchange whose element put a value
// into the owner.  Only the owner calls the body.
template <class Owner>
class HeapSlotExchange final : ::foundation::NoObject<HeapSlotExchange<Owner>> {
    friend Owner;

    using T = typename Owner::element_type;

    // Moves value into the slot at index, and gives back the element that the
    // slot held.  The body has three arms by the element.  An element whose
    // move is the copy of its bytes and whose assignment runs no code of a
    // caller (AssignRunsCode of foundation/core/Owner.h), such as a number and
    // a sealed class, moves out, and the value takes its place by an
    // assignment.  A bare owner takes this arm too: the move emptied the slot,
    // so the assignment over it releases nothing.  An element whose move and
    // end run no code of a caller (MoveRunsCode) moves out, the moved-from
    // element ends in its slot, and the value starts there.  MoveRunsCode
    // reads no assignment, so only the first arm assigns.  The move and the
    // assignment of each other element can reach the owner through a second
    // name (the code of an element of foundation/core/Owner.h).  So the owner
    // holds no storage while they run, the body reads the slot through the
    // state that it took out, and a value that such code put into the owner
    // ends the process.  The body moves from value one time.  Complexity:
    // O(1).
    [[nodiscard]] CRUCIBLE_INLINE static constexpr T run_(Owner& owner, std::size_t index, T&& value) noexcept {
        if constexpr ((std::is_trivially_move_constructible_v<T> && !AssignRunsCode<T>) || BareOwner<T>) {
            T* const first = owner.state_.first;
            T held = std::move(first[index]);
            first[index] = std::move(value);
            return held;
        } else if constexpr (!MoveRunsCode<T>) {
            T* const first = owner.state_.first;
            T held = static_cast<T&&>(first[index]);
            restart_moved_slot_(first + index, static_cast<T&&>(value));
            return held;
        } else {
            auto lent = owner.take_state_();
            T held = std::move(lent.first[index]);
            lent.first[index] = std::move(value);
            if (owner.state_.first != nullptr) [[unlikely]] {
                Owner::report_changed_();
            }
            owner.state_ = lent;
            return held;
        }
    }
};

// The fatal exit of a writer of mint_heap_array_written that left elements
// with no write, or that gave elements past the last one.
[[noreturn]] CRUCIBLE_COLD inline void refuse_written_array_(std::size_t count, std::size_t unwritten,
                                                             std::size_t refused) noexcept {
    fatal("the writer of mint_heap_array_written left {} of {} elements with no write, and gave {} elements past "
          "the last one",
          unwritten, count, refused);
}

// The fatal exit of a run-time count past the bound of a layout of its
// element (HeapCount::expect_fits), with the reason of the caller.  It is no
// template, so each element type shares it.
[[noreturn]] CRUCIBLE_COLD inline void refuse_heap_count_(Fmt<> why) noexcept { fatal(why); }

}  // namespace detail

// A count of the elements of a HeapArray of T at Align: zero to kMostElements,
// the most objects of T that a layout at the alignment Align holds
// (kMostLayoutObjects of foundation/alloc/Layout.h).  The four mints that
// take a count take one, so the mint tests no count: the bound holds before
// the call.  The count holds its element and its alignment in its type, so
// a count of one element type is no count of another.  Its doors prove the
// bound once, where the count enters:
//   constant<N>()   a count of a constant, which the constraint bounds
//   of(array)       the count of an array of the same element and alignment,
//                   which a layout held, with no test
//   of(slots)       the count of a SlotCount of the same element and
//                   alignment, with no test
//   of_width(raw)   the count of an unsigned number whose type bounds it
//   expect_fits(raw, why)
//                   the count of a run-time number, which ends the process
//                   with the reason why past the bound
//   check(raw)      the count of a run-time number, or none past the bound,
//                   for a caller that handles a count past the bound
// Zero is a count, and the mint of zero elements gives the empty array.  The
// constructor of a count is private, so no other door builds one, and the
// seal makes its assignment user-provided, so std::bit_cast builds none.  A
// value past the bound is the niche of an Option of a count, so such an
// Option is one word.
template <class T, std::size_t Align>
    requires ::foundation::alloc::LayoutType<T> && detail::HeapArrayAlignment<T, Align>
class HeapCount final {
public:
    // The most elements of a count.
    static constexpr std::size_t kMostElements = ::foundation::alloc::kMostLayoutObjects<T, Align>;

    constexpr HeapCount(HeapCount const&) noexcept = default;
    constexpr HeapCount(HeapCount&&) noexcept = default;
    constexpr HeapCount& operator=(HeapCount const&) noexcept = default;
    constexpr HeapCount& operator=(HeapCount&&) noexcept = default;
    ~HeapCount() = default;

    // The count of raw elements, or none for a count past kMostElements: the
    // boundary of a run-time number, for a caller that handles a count past
    // the bound.  An Option<HeapCount>, whose body comes after the class,
    // because the Option reads the niche of the complete class.  Complexity:
    // one compare.
    [[nodiscard]] static constexpr auto check(std::size_t raw) noexcept;

    // The count of raw elements, which the caller states fits a layout: a
    // count past kMostElements ends the process with the reason of the
    // caller, in one step.  The failure arm calls one cold function that is
    // no template, so a call instantiates no Option and no expect for its
    // element type.  Complexity: one compare.
    [[nodiscard]] static constexpr HeapCount expect_fits(std::size_t raw, Fmt<> why) noexcept {
        if (raw > kMostElements) [[unlikely]] {
            detail::refuse_heap_count_(why);
        }
        return HeapCount{raw};
    }

    // The count of the constant Count, which the constraint bounds by
    // kMostElements.  Complexity: none at run time.
    template <std::size_t Count>
        requires(Count <= kMostElements)
    [[nodiscard]] static consteval HeapCount constant() noexcept {
        return HeapCount{Count};
    }

    // The count of the elements of array, in each place of storage.  Each door
    // that writes the state of a HeapArray takes its count from a HeapCount of
    // the element and the alignment, so its count is at most kMostElements, and
    // the door tests nothing.  The door is a template, so its body reads the array
    // only at a call, after the class of the array.  Complexity: O(1).
    template <OwnerPlace Place>
    [[nodiscard]] static constexpr HeapCount of(HeapArray<T, Place, Align> const& array) noexcept {
        return HeapCount{array.size()};
    }

    // The count of a slot count of the element and the alignment, which its
    // own doors bound by the same most objects.  Complexity: O(1).
    [[nodiscard]] static constexpr HeapCount of(::foundation::alloc::SlotCount<T, Align> slots) noexcept
        requires ::foundation::alloc::SlotLayoutShape<T, Align>
    {
        return HeapCount{slots.raw()};
    }

    // The count of an unsigned number whose type bounds it by kMostElements,
    // such as a std::uint32_t count of elements of at most 256 bytes.  The
    // largest value of the type is at most the bound, so the door tests
    // nothing.  A wider type, such as std::size_t, binds to no door here, and
    // takes check.  Complexity: none at run time.
    template <class Unsigned>
        requires std::is_unsigned_v<Unsigned> && (!std::is_same_v<Unsigned, bool>)
              && (static_cast<std::size_t>(static_cast<Unsigned>(~Unsigned{0})) <= kMostElements)
    [[nodiscard]] static constexpr HeapCount of_width(Unsigned raw) noexcept {
        return HeapCount{static_cast<std::size_t>(raw)};
    }

    // The count.  The doors build only a count from zero to kMostElements, so
    // the read states that bound to the optimizer, and the checks of the
    // layout of the mint fold away.  The niche value is no count, and no door
    // reads it through raw().
    [[nodiscard]] constexpr std::size_t raw() const noexcept {
        std::size_t const count = count_;
        // The private constructor and its doors prove the bound.
        if (count > kMostElements) assume_unreachable();
        return count;
    }

    [[nodiscard]] constexpr ElementCount elements() const noexcept { return ElementCount{raw()}; }

    [[nodiscard]] constexpr bool operator==(HeapCount const& other) const noexcept { return count_ == other.count_; }

    // The niche of an Option of a count (the niche protocol of
    // foundation/core/Choice.h): the largest std::size_t, which no count
    // holds, because no layout holds that many objects.
    [[nodiscard]] static constexpr HeapCount niche_empty(niche_key<HeapCount> const& /*key*/) noexcept {
        return HeapCount{~std::size_t{0}};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<HeapCount> const& /*key*/) const noexcept {
        return count_ == ~std::size_t{0};
    }

private:
    constexpr explicit HeapCount(std::size_t count) noexcept : count_{count} {}

    std::size_t count_{0};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

template <class T, std::size_t Align>
    requires ::foundation::alloc::LayoutType<T> && detail::HeapArrayAlignment<T, Align>
constexpr auto HeapCount<T, Align>::check(std::size_t raw) noexcept {
    using Checked = Option<HeapCount>;
    if (raw > kMostElements) return Checked{none};
    return Checked::some(HeapCount{raw});
}

// The arguments of mint_heap_array and mint_heap_array_copy: an element that
// copies with no throw, an alignment of the storage, and the token of a place
// of storage (StoragePlace of foundation/core/Storage.h).
template <class T, std::size_t Align, class Marker>
concept CanMintHeapArray = OwnedElement<T> && detail::HeapArrayAlignment<T, Align> && StoragePlace<Marker>
                        && std::is_nothrow_copy_constructible_v<T>;

// The arguments of mint_heap_array_with: an alignment of the storage, the token
// of its place, and an init that gives a T for each position with no throw.
// The result is a T and not a type that converts to T, so the
// mint builds each element from it in place, with no copy and no move.  An
// element that does not copy or move, such as an Atomic, passes.  init holds
// no linear value by value (ArmsHoldNoLinearValue of
// foundation/core/DoorGates.h): the mint calls it for each position and ends
// it, and a call is no consume.  The mint lends init no borrow, so init has
// no store gate.
template <class T, std::size_t Align, class Marker, class Init>
concept CanMintHeapArrayWith =
    OwnedElement<T> && detail::HeapArrayAlignment<T, Align> && StoragePlace<Marker>
    && ::foundation::linear::LentNothrowCall<Init&, std::size_t>
    && std::same_as<::foundation::linear::lent_result_t<Init&, std::size_t>, T> && ArmsHoldNoLinearValue<Init>;

// The arguments of mint_heap_array_zeroed: an element whose lifetime starts
// over its bytes (foundation/Lifetime.h), and of which each bit pattern is a
// value (BitValid), so zero in each byte is a value.  A bool, an enumeration
// with an enumerator, a pointer and a proof do not pass.
template <class T, std::size_t Align, class Marker>
concept CanMintHeapArrayZeroed = OwnedElement<T> && detail::HeapArrayAlignment<T, Align> && StoragePlace<Marker>
                              && ::foundation::lifetime::ImplicitLifetimeThroughout<T> && BitValid<T>;

// WriteLease

// The write-only lease of the fresh elements of mint_heap_array_written.
// The lease writes the elements in order, from the first, and each element
// one time.  It has no read: no view(), no get() and no reference to an
// element.  So the writer reads no element that has no write.  The mint
// gives the writer a lease, and it gives the HeapArray only after the
// writer wrote each element.
//
//   put(value)      writes value into the next element
//   put_run(run)    writes the elements of a View into the next elements
//   remaining()     the count of elements with no write
//
// A write past the last element writes nothing, and the mint then ends the
// process when the writer returns.  The lease does not copy and does not
// move, so it stays in the frame of the mint.
template <class T>
    requires CopyElement<T>
class [[nodiscard]] WriteLease final {
    T* next_ = nullptr;
    std::size_t remaining_ = 0;
    std::size_t refused_ = 0;
    // The seal refuses a lease from a byte image, so only the constructor
    // makes one.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    // The count elements at first, with the key that only HeapArrayDoor
    // builds.  first is not null when count is above zero.
    constexpr WriteLease(detail::HeapArrayKey const& /*key*/, T* first, std::size_t count) noexcept
        : next_{first}, remaining_{count} {}

    WriteLease(WriteLease const&) = delete("a WriteLease lends the elements of one mint, and a copy would write them "
                                           "two times");
    WriteLease& operator=(WriteLease const&) = delete("a WriteLease lends the elements of one mint");

    [[nodiscard]] constexpr std::size_t remaining() const noexcept { return remaining_; }

    // The count of elements that a write past the last element gave.
    [[nodiscard]] constexpr std::size_t refused() const noexcept { return refused_; }

    // Writes value into the next element.  Complexity: O(1).
    void put(T const& value) & noexcept {
        if (remaining_ == 0) [[unlikely]] {
            ++refused_;
            return;
        }
        *next_ = value;
        ++next_;
        --remaining_;
    }

    // Writes each element of run into the next elements, in order: one
    // copy of bytes.  run is no part of this lease, because the array does
    // not exist before the mint returns.  No type tells the entry of the copy
    // so, thus it takes two runs that can overlap.  A run longer than
    // remaining() writes nothing.  Complexity: O(run.size()).
    CRUCIBLE_INLINE void put_run(View<T const> run) & noexcept {
        std::size_t const count = run.size();
        if (count > remaining_) [[unlikely]] {
            refused_ += count;
            return;
        }
        ::foundation::os::copy_run<::foundation::os::RunRelation::may_overlap>(
            next_, first_of_(detail::BaseLayerRead{}, run), count);
        next_ += count;
        remaining_ -= count;
    }
};

// The arguments of mint_heap_array_written: an element whose lifetime starts
// over its bytes, and that a move of bytes writes (CopyElement).  The
// writer takes the WriteLease with no throw, and it passes the gates of a
// body (FrameGates of foundation/core/DoorGates.h).  It holds no linear value
// by value: the mint calls it and ends it, and a call is no consume.  The
// lease is a local of the mint, so the writer stores no borrow outside the
// call.
template <class T, std::size_t Align, class Marker, class Writer>
concept CanMintHeapArrayWritten = OwnedElement<T> && detail::HeapArrayAlignment<T, Align> && StoragePlace<Marker>
                               && ::foundation::lifetime::ImplicitLifetimeThroughout<T> && CopyElement<T>
                               && ::foundation::linear::LentNothrowCall<Writer&, WriteLease<T>&> && FrameGates<Writer>;

// A HeapArray owns its elements alone, so it moves between threads as its
// element does (foundation/Transfer.h).
template <class T, OwnerPlace Place, std::size_t Align>
    requires OwnedElement<T> && detail::HeapArrayAlignment<T, Align>
class [[nodiscard]][[= ::foundation::linear::linear_when<::foundation::linear::is_linear_type(^^T)>]]
                   [[= ::foundation::transfer::by_arguments{}]][[= equal_parts{}]][[= keeps_storage_in_move{}]]
    HeapArray final
    : public RunReadVerbs<HeapArray<T, Place, Align>, T, dynamic_extent, dynamic_extent, ReadVerbSet::all_verbs>,
      public OwnerCore<detail::owner::HeapArrayState<T, Align, detail::block_place_t<Place>>,
                       HeapArray<T, Place, Align>> {
    using BlockPlace = detail::block_place_t<Place>;
    using State = detail::owner::HeapArrayState<T, Align, BlockPlace>;
    using Fresh = FreshHeapElements<T, Align, BlockPlace>;
    using Core = OwnerCore<State, HeapArray>;
    // The proof of a take that the mint holds the token of the place.
    using Right = detail::PlaceRight<typename State::facts::place>;
    // The key of the run, for the frame door frame_run_, a friend.
    using Core::run_key_;

    template <class Element, class Owner, class Slot>
        requires HeapUpdatableElement<Element>
    friend class detail::HeapUpdateFrame;

    template <class HeldOwner, class Brand>
    friend class Keyed;

    // The door of the columns of foundation/core/Columns.h gives an array the
    // storage of the allocation door whose elements mint_heap_columns built.
    friend class ColumnsFrameKeyDoor;

    // The read verbs view, the loop, get and the iteration verbs come from the
    // base RunReadVerbs.  The empty base stands first, and the array stays a
    // bare owner (BareOwner of foundation/core/Owner.h).
    using Reads = RunReadVerbs<HeapArray, T, dynamic_extent, dynamic_extent, ReadVerbSet::all_verbs>;

    // The View of the const elements, which view() of the base gives.  The
    // mint bounds the count and gives storage for each count above zero, so
    // the View comes through the key of an owner on the core, with no check.
    // An assume of these two facts on the members gave the loop of the probe
    // heap_array_sum two checks and a spill to the stack.  A write takes
    // with_element for one element, or the frame door with_mut for the run, so
    // no two Views of one array write the same elements.
    [[nodiscard]] friend constexpr View<T const> read_run_(RunReadKey const& /*key*/,
                                                           HeapArray const& array CRUCIBLE_LIFETIMEBOUND) noexcept {
        return View<T const>{array.run_key_(), array.state_.first, array.state_.count};
    }
    friend void read_run_(RunReadKey const& key, HeapArray const&& array) =
        delete("the run of a temporary array ends with the full expression: name the array first");

    // The first element, which get() of the base reads with size().
    [[nodiscard]] friend constexpr T const* read_first_(RunReadKey const& /*key*/,
                                                        HeapArray const& array CRUCIBLE_LIFETIMEBOUND) noexcept {
        return array.state_.first;
    }
    friend void read_first_(RunReadKey const& key, HeapArray const&& array) =
        delete("an element of a temporary array ends with the full expression: name the array first");

    // The body of exchange, and its fatal exit for an element that put a value
    // into this array while the exchange moved an element.
    friend class detail::HeapSlotExchange<HeapArray>;
    [[noreturn]] CRUCIBLE_INLINE static void report_changed_() noexcept { detail::report_heap_array_changed_(); }

    // The slot at position for the frame of update, before and after its
    // body.  A position at or past the count of this time ends the process.
    [[nodiscard]] constexpr T& slot_of_update_(std::size_t position) noexcept {
        if (position >= this->state_.count) [[unlikely]] {
            detail::report_heap_update_past_count_(position, this->state_.count);
        }
        return this->state_.first[position];
    }

    // The slot door: on_some gets the element at position in place, as T&,
    // for the time of the call, and at or past size() on_none runs.  Its one
    // caller is the holder Keyed, whose gate keeps each arm away from a
    // second door of the holder.  The body is the body of the element door,
    // with no forced inline, so a door of the holder has the code of that
    // door.  The two arms give the same type, which borrows only from calls.
    // Complexity: one compare, and the cost of the arm.
    template <class OnSome, class OnNone>
        requires ::foundation::linear::LentCall<OnSome, T&> && ::foundation::linear::LentCall<OnNone>
              && std::same_as<::foundation::linear::lent_result_t<OnSome, T&>,
                              ::foundation::linear::lent_result_t<OnNone>>
              && BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<OnNone>>
              && ArmsHoldNoLinearValue<OnSome, OnNone> && ArmsStoreNoBorrowOutside<OnSome, OnNone>
    constexpr ::foundation::linear::lent_result_t<OnNone>
    lend_slot_(std::size_t position, OnSome&& on_some,
               OnNone&& on_none) & noexcept(::foundation::linear::LentNothrowCall<OnSome, T&>
                                            && ::foundation::linear::LentNothrowCall<OnNone>) {
        if (position >= this->state_.count) {
            return ::foundation::linear::call_lent(static_cast<OnNone&&>(on_none));
        }
        return ::foundation::linear::call_lent(static_cast<OnSome&&>(on_some), this->state_.first[position]);
    }

    // The body of the two copy constructors: a copy of each element of
    // source, in order, in new storage of count elements.  count is the
    // count of source, from expect_fits for a View or from HeapCount::of for
    // an array.  An element whose copy is its bytes (CopyElement) goes with
    // one copy of the run: the storage is fresh, so the two runs are apart.
    // For each other element, the loop runs a cursor over source, so it writes
    // count elements.  Complexity: one allocation and O(count) copies.
    [[nodiscard]] explicit HeapArray(detail::HeapArrayKey const& /*key*/, detail::CopyTag /*tag*/, Right const& right,
                                     View<T const> source, HeapCount<T, Align> count) noexcept {
        std::size_t const elements = count.raw();
        if (elements == 0) {
            return;
        }
        T* const first = detail::allocate_heap_elements_<T, Align, BlockPlace>(right, count);
        if constexpr (CopyElement<T>) {
            // The storage holds the count of source, so the copy cannot refuse it.
            static_cast<void>(::foundation::core::copy(View<T>{HeapArray::run_key_(), first, elements}, source));
        } else {
            T* target = first;
            for (T const& element : source) {
                ::new(static_cast<void*>(target)) T(element);
                ++target;
            }
        }
        this->state_ = State{first, elements};
    }

public:
    using element_type = T;

    // The empty array: no element and no storage.
    [[nodiscard]] constexpr HeapArray() noexcept = default;

    // A copy of fill in each element of fresh storage at the alignment Align,
    // with the key that only HeapArrayDoor builds.  Fresh storage of no
    // element gives the empty array.  Complexity: O(count) copies.
    [[nodiscard]] explicit HeapArray(detail::HeapArrayKey const& /*key*/, Fresh fresh, T const& fill) noexcept
        requires std::is_nothrow_copy_constructible_v<T>
    {
        std::size_t const count = fresh.count().raw();
        if (count == 0) {
            return;
        }
        T* const first = std::move(fresh).take_storage();
        detail::build_copies_(first, count, fill);
        this->state_ = State{first, count};
    }

    // Each element of fresh storage built in place from init(position), in
    // the order of the positions.  The result of init is a T, so the element
    // takes it with no copy and no move.  The loop runs a cursor to the end
    // of the storage, so GCC bounds each write by the storage of the
    // allocation door.  With an index loop, -Wstringop-overflow at -O3 sees a
    // write past the storage on a path that does not run.  Complexity:
    // O(count) calls of init.
    template <class Init>
        requires ::foundation::linear::LentNothrowCall<Init&, std::size_t>
              && std::same_as<::foundation::linear::lent_result_t<Init&, std::size_t>, T>
    [[nodiscard]] explicit HeapArray(detail::HeapArrayKey const& /*key*/, detail::BuildEachTag /*tag*/, Fresh fresh,
                                     Init& init) noexcept {
        std::size_t const count = fresh.count().raw();
        if (count == 0) {
            return;
        }
        T* const first = std::move(fresh).take_storage();
        T* const end = first + count;
        std::size_t position = 0;
        // init takes the position as an rvalue, so the rule view-escape refuses an element that
        // borrows it.
        for (T* slot = first; slot != end; ++slot) {
            ::new(static_cast<void*>(slot)) T(::foundation::linear::call_lent(init, std::size_t{position}));
            ++position;
        }
        this->state_ = State{first, count};
    }

    // A copy of each element of source, in order.  A View can hold more
    // elements than a layout of the element holds, so its count enters
    // through expect_fits: one compare, and a count past the bound ends the
    // process before the allocation.  Complexity: one allocation and
    // O(source.size()) copies.
    [[nodiscard]] explicit HeapArray(detail::HeapArrayKey const& key, detail::CopyTag tag, Right const& right,
                                     View<T const> source) noexcept
        requires std::is_nothrow_copy_constructible_v<T>
        : HeapArray{key, tag, right, source,
                    HeapCount<T, Align>::expect_fits(source.size(), "a copied View fits a layout of its element")} {}

    // A copy of each element of source, an array of the same element and
    // alignment, in order.  Its count is a count of a layout
    // (HeapCount::of), so the copy tests no count.  Complexity: one
    // allocation and O(source.size()) copies.
    template <OwnerPlace Source>
        requires std::is_nothrow_copy_constructible_v<T>
    [[nodiscard]] explicit HeapArray(detail::HeapArrayKey const& key, detail::CopyTag tag, Right const& right,
                                     HeapArray<T, Source, Align> const& source) noexcept
        : HeapArray{key, tag, right, source.view(), HeapCount<T, Align>::of(source)} {}

    // Zero in each byte of fresh storage.  The allocation door is an
    // allocation function (the attribute malloc in foundation/core/Heap.h),
    // so its storage starts the lifetime of each element of an
    // implicit-lifetime type with no write.  Each bit pattern of T is a
    // value, so each element holds the value of its zero bytes.
    // Complexity: one write of count * sizeof(T) bytes.
    [[nodiscard]] explicit HeapArray(detail::HeapArrayKey const& /*key*/, detail::ZeroTag /*tag*/, Fresh fresh) noexcept
        requires ::foundation::lifetime::ImplicitLifetimeThroughout<T> && BitValid<T>
    {
        std::size_t const count = fresh.count().raw();
        if (count == 0) {
            return;
        }
        T* const first = std::move(fresh).take_storage();
        __builtin_memset(static_cast<void*>(first), 0, count * sizeof(T));
        this->state_ = State{first, count};
    }

    // The elements of fresh storage that writer(lease) writes through a
    // WriteLease.  The allocator starts the lifetime of each element before
    // the writer runs, as for the zeroed array, and the lease writes each
    // element before any code can read it.  The writer runs also for fresh
    // storage of no element, with a lease of no element.  A writer that
    // leaves an element with no write, or that gives an element past the last
    // one, ends the process.  The storage goes back to the allocation door
    // first, and each element is trivially destructible.  The check is a
    // plain branch, so it holds under each contract semantic.  Complexity:
    // the writes of the writer.
    template <class Writer>
        requires ::foundation::lifetime::ImplicitLifetimeThroughout<T> && CopyElement<T>
              && ::foundation::linear::LentNothrowCall<Writer&, WriteLease<T>&>
    [[nodiscard]] explicit HeapArray(detail::HeapArrayKey const& key, detail::WriteTag /*tag*/, Fresh fresh,
                                     Writer& writer) noexcept {
        std::size_t const count = fresh.count().raw();
        T* const first = std::move(fresh).take_storage();
        WriteLease<T> lease{key, first, count};
        ::foundation::linear::call_lent(writer, lease);
        if (lease.remaining() != 0 || lease.refused() != 0) [[unlikely]] {
            Core::release_held_(State{first, count});
            detail::refuse_written_array_(count, lease.remaining(), lease.refused());
        }
        this->state_ = State{first, count};
    }

    // The core of foundation/core/Owner.h gives the moves and the end of an
    // array.  The assignment ends each element that this array holds after
    // it takes other, so other can live in one of those elements.  The
    // assignment drops the elements, so an array of a linear element has
    // none.
    [[nodiscard]] constexpr HeapArray(HeapArray&&) noexcept
        requires(!StayingPlace<Place>)
    = default;
    constexpr HeapArray& operator=(HeapArray&&) noexcept
        requires(DroppablePayload<T> && !StayingPlace<Place>)
    = default;
    HeapArray& operator=(HeapArray&&)
        requires(!DroppablePayload<T>)
    = delete("an assignment drops the elements that the HeapArray holds, and a linear element must not be dropped: "
             "build a new HeapArray instead");

    HeapArray(HeapArray const&) = delete("a HeapArray owns its storage alone: a copy would free the storage two times");
    HeapArray&
    operator=(HeapArray const&) = delete("a HeapArray owns its storage alone: a copy would free the storage two times");

    CRUCIBLE_OWNER_OF_A_MEMBER(HeapArray, HeapArray<T, End, Align>);

    [[nodiscard]] constexpr std::size_t size() const noexcept { return this->state_.count; }

    // The run of the elements for the frame door with_mut: a View that writes
    // them.  The key of a frame keeps each caller outside the base out, so
    // only a frame door gives a View that writes the elements of an array.
    [[nodiscard]] friend constexpr View<T> frame_run_(detail::FrameKey const& /*key*/, HeapArray& array) noexcept {
        return View<T>{HeapArray::run_key_(), array.state_.first, array.state_.count};
    }

    // The lend of the run to the free frame door with_mut (MovedFrameOwner):
    // lend gets the run of frame_run_, and the array lives in the frame of the
    // door while lend runs.
    template <class Lend>
    friend constexpr decltype(auto) lend_frame_run_(detail::FrameKey const& key, HeapArray& array,
                                                    Lend&& lend) noexcept {
        return ::foundation::linear::call_lent(static_cast<Lend&&>(lend), frame_run_(key, array));
    }

    // The frame door of one element (the element door): on_some gets the
    // element at position in place, for the time of the call, and at or past
    // size() on_none runs.  The two arms give the same type, which holds no
    // borrow, so no reference to the element leaves the door.  A const array
    // gives a const element.  No type holds the count of a HeapArray, so the
    // position is a count, as for get().  The door that is not const takes
    // only an element that two threads can write at the same time
    // (Synchronized of foundation/Transfer.h).  Another name of the array,
    // such as a capture of an arm, could replace the storage while an arm
    // holds a plain element.  So a plain element takes set, exchange or
    // update, or the holder Keyed (foundation/core/Keyed.h).
    // Complexity: one compare, and the cost of the arm.
    template <class OnSome, class OnNone>
        requires ::foundation::transfer::Synchronized<T> && LentElement<T> && ::foundation::linear::LentCall<OnSome, T&>
              && ::foundation::linear::LentCall<OnNone>
              && std::same_as<::foundation::linear::lent_result_t<OnSome, T&>,
                              ::foundation::linear::lent_result_t<OnNone>>
              && BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<OnNone>>
              && ArmsHoldNoLinearValue<OnSome, OnNone> && ArmsStoreNoBorrowOutside<OnSome, OnNone>
    [[= ::foundation::linear::borrow_match{}]] constexpr ::foundation::linear::lent_result_t<OnNone>
        with_element(std::size_t position, OnSome&& on_some,
                     OnNone&& on_none) & noexcept(::foundation::linear::LentNothrowCall<OnSome, T&>
                                                  && ::foundation::linear::LentNothrowCall<OnNone>) {
        if (position >= this->state_.count) {
            return ::foundation::linear::call_lent(static_cast<OnNone&&>(on_none));
        }
        return ::foundation::core::call_arm(*this, static_cast<OnSome&&>(on_some), this->state_.first[position]);
    }
    template <class OnSome, class OnNone>
        requires(!::foundation::transfer::Synchronized<T>)
                 && ::foundation::linear::LentCall<OnSome, T&> && (!::foundation::linear::LentCall<OnSome, T const&>)
    void with_element(std::size_t position, OnSome&& on_some, OnNone&& on_none) & =
        delete("a HeapArray lends an element that an arm writes in place only when two threads can write the element "
               "(Synchronized), because another name of the array could replace its storage while the arm holds the "
               "element: call set, exchange or update(position, body), or hold the array in a holder Keyed "
               "(foundation/core/Keyed.h) and call with_element(position, on_some, on_none)");
    template <class OnSome, class OnNone>
        requires ::foundation::linear::LentCall<OnSome, T const&> && ::foundation::linear::LentCall<OnNone>
              && std::same_as<::foundation::linear::lent_result_t<OnSome, T const&>,
                              ::foundation::linear::lent_result_t<OnNone>>
              && BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<OnNone>>
              && ArmsHoldNoLinearValue<OnSome, OnNone> && ArmsStoreNoBorrowOutside<OnSome, OnNone>
    [[= ::foundation::linear::borrow_match{}]] constexpr ::foundation::linear::lent_result_t<OnNone>
        with_element(std::size_t position, OnSome&& on_some,
                     OnNone&& on_none) const& noexcept(::foundation::linear::LentNothrowCall<OnSome, T const&>
                                                       && ::foundation::linear::LentNothrowCall<OnNone>) {
        if (position >= this->state_.count) {
            return ::foundation::linear::call_lent(static_cast<OnNone&&>(on_none));
        }
        return ::foundation::core::call_arm(*this, static_cast<OnSome&&>(on_some),
                                            static_cast<T const*>(this->state_.first)[position]);
    }
    template <class OnSome, class OnNone>
        requires ::foundation::transfer::Synchronized<T> && (!ArmsHoldNoLinearValue<OnSome, OnNone>)
    void with_element(std::size_t position, OnSome&& on_some,
                      OnNone&& on_none) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class OnSome, class OnNone>
        requires(!ArmsHoldNoLinearValue<OnSome, OnNone>)
    void with_element(std::size_t position, OnSome&& on_some,
                      OnNone&& on_none) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // Arms that hold no linear value, of which one stores a borrow outside
    // the door, bind to these overloads, so the refusal gives its reason
    // (ArmsStoreNoBorrowOutside of foundation/core/DoorGates.h).  The capture
    // facts come before the call.
    template <class OnSome, class OnNone>
        requires ::foundation::transfer::Synchronized<T> && ArmsHoldNoLinearValue<OnSome, OnNone>
                  && (!ArmsStoreNoBorrowOutside<OnSome, OnNone> || StoringElementBody<OnSome, T>)
                  && ::foundation::linear::LentCall<OnSome, T&> && ::foundation::linear::LentCall<OnNone>
    void with_element(std::size_t position, OnSome&& on_some,
                      OnNone&& on_none) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class OnSome, class OnNone>
        requires ArmsHoldNoLinearValue<OnSome, OnNone> && (!ArmsStoreNoBorrowOutside<OnSome, OnNone>)
                  && ::foundation::linear::LentCall<OnSome, T const&> && ::foundation::linear::LentCall<OnNone>
    void with_element(std::size_t position, OnSome&& on_some,
                      OnNone&& on_none) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class OnSome, class OnNone>
    void with_element(std::size_t position, OnSome&& on_some, OnNone&& on_none) && =
        delete("a frame door of a temporary HeapArray lends an element of storage that the full expression frees");
    template <class OnSome, class OnNone>
    void with_element(std::size_t position, OnSome&& on_some, OnNone&& on_none) const&& =
        delete("a frame door of a temporary HeapArray lends an element of storage that the full expression frees");

    // Moves value into the element at position, and gives back the element
    // that it held.  The door takes no body.  A body of the element door
    // that moves a value with a borrow into the element must capture that
    // value, and the store check of the door refuses such a capture.  The
    // position is below size(): no type holds the count of a HeapArray, so a
    // position at or past it ends the process.  The door tests the position,
    // and the body is detail::HeapSlotExchange, with its three arms by the
    // element: an element whose code cannot run moves in place, and the array
    // holds no storage while the code of each other element runs.  The door
    // inlines, because the value doors run in the loops of each op.
    // Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE constexpr T exchange(std::size_t position, T value) & noexcept
        requires std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T>
    {
        if (position >= this->state_.count) [[unlikely]] {
            detail::report_heap_exchange_past_count_(*this, position);
        }
        return detail::HeapSlotExchange<HeapArray>::run_(*this, position, static_cast<T&&>(value));
    }
    void exchange(std::size_t position, T value) && =
        delete("an exchange in a temporary HeapArray writes storage that the full expression frees");
    void exchange(std::size_t position, T value) const& = delete("a const HeapArray has no writer of its elements");

    // The value doors of one element: set puts value at position and ends the
    // old element.  The door takes the value as an argument, so no code of the
    // caller runs while it writes.  It runs through exchange, so the code of
    // the element runs while the array holds no storage, and the old element
    // ends after the door.  A position at or past size() ends the process, as
    // for exchange.  Complexity: O(1), and the cost of the move and of the end.
    CRUCIBLE_INLINE constexpr void set(std::size_t position, T const& value) & noexcept
        requires std::is_nothrow_copy_constructible_v<T> && std::is_nothrow_move_constructible_v<T>
              && std::is_nothrow_move_assignable_v<T> && DroppablePayload<T>
    {
        static_cast<void>(exchange(position, T(value)));
    }
    CRUCIBLE_INLINE constexpr void set(std::size_t position, T&& value) & noexcept
        requires std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T> && DroppablePayload<T>
    {
        static_cast<void>(exchange(position, static_cast<T&&>(value)));
    }
    void set(std::size_t position,
             T value) && = delete("a set in a temporary HeapArray writes storage that the full expression frees");
    void set(std::size_t position, T value) const& = delete("a const HeapArray has no writer of its elements");

    // The update door of one element: body gets a copy of the element at
    // position, and then the door puts the copy in the place of the element
    // (detail::HeapUpdateFrame).  The door gives the result of body, which
    // borrows only from calls.  No reference into the storage lives while body runs,
    // so a second door of the array, through a helper or a second name, finds
    // whole elements.  Such a door can replace the storage, so the frame finds
    // the slot again after body, and a position at or past the count of that
    // time ends the process.  A nested update or a nested set of the same
    // element loses its write when the door puts the copy back.  That is a
    // wrong value and no memory error, and a build with the test oracles ends
    // the process then, as update of a FixedArray does.  The copy and the
    // put-back run while the array holds its storage, so the element is
    // trivially copyable (HeapUpdatableElement): no code of it runs there.
    // Complexity: O(1), and the cost of body, of one copy and of one move.
    template <class Body>
        requires HeapUpdatableElement<T> && LentElement<T> && ::foundation::linear::LentCall<Body, T&>
              && BorrowsOnlyFromCalls<detail::body_result_t<Body, T&>> && FrameGates<Body>
    [[= ::foundation::linear::borrow_match{}]]
        CRUCIBLE_INLINE constexpr auto update(std::size_t position,
                                              Body&& body) & noexcept(::foundation::linear::LentNothrowCall<Body, T&>) {
        ::foundation::core::admit_arm(*this, body);
        ::foundation::linear::lend_kept(body);
        detail::HeapUpdateFrame<T, HeapArray, std::size_t> frame{*this, position, slot_of_update_(position)};
        return frame.run(static_cast<Body&&>(body));
    }
    template <class Body>
        requires LinearElementBody<Body, T>
    void update(std::size_t position, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires HeapUpdatableElement<T> && StoringElementBody<Body, T>
    void update(std::size_t position, Body&& body) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
        requires UpdatableElement<T> && (!std::is_trivially_copyable_v<T>)
                  && ::foundation::linear::LentCall<Body, T&> && ArmsHoldNoLinearValue<Body>
    void update(std::size_t position, Body&& body) & =
        delete("update of a HeapArray copies the element out of the storage and puts it back while the array holds the "
               "storage, and code of the copy or of the assignment could free the storage: take a trivially copyable "
               "element, or take exchange or set");
    template <class Body>
        requires(!CopiedOutElement<T>) && ::foundation::linear::LentCall<Body, T&> && ArmsHoldNoLinearValue<Body>
    void update(std::size_t position, Body&& body) & = delete(
        "update gives the body a copy of the element and moves the copy back, so the element copies and moves with no "
        "throw: take an element that does not copy with exchange");
    template <class Body>
        requires CopiedOutElement<T> && (!PutBackElement<T>)
                  && ::foundation::linear::LentCall<Body, T&> && ArmsHoldNoLinearValue<Body>
    void update(std::size_t position, Body&& body) & = delete(
        "update of an element with no nothrow assignment ends the element in its slot and starts the copy there, so "
        "the move and the end of the element run no code: give the element a nothrow assignment, or take exchange");
    template <class Body>
    void update(std::size_t position, Body&& body) && =
        delete("an update in a temporary HeapArray writes storage that the full expression frees");
    template <class Body>
    void update(std::size_t position, Body&& body) const& = delete("a const HeapArray has no writer of its elements");

    // Two arrays are equal when they hold the same count of elements, and
    // each element equals the element at the same position of the other.
    // They order as the first pair of elements that differ, or as their
    // counts when one is a prefix of the other.  equal and order of the
    // Protocol family compare the elements.
    [[nodiscard]] friend constexpr bool operator==(HeapArray const& left, HeapArray const& right) noexcept
        requires Equatable<T>
    {
        return ::foundation::core::equal(left.view(), right.view());
    }
    [[nodiscard]] friend constexpr std::strong_ordering operator<=>(HeapArray const& left,
                                                                    HeapArray const& right) noexcept
        requires Orderable<T>
    {
        return ::foundation::core::order(left.view(), right.view());
    }
};

// The one door of a HeapArray: count copies of fill at the alignment Align,
// in new storage of a place.  The count holds the element and the alignment of
// the array, and fill converts to the element.  The token of the place comes
// first, so each allocation shows at its call, and its type is the place of the
// array.  The count states its bound, so the layout of the storage takes no
// test.  Complexity: one allocation and O(count) copies.
//
// The mints of an array have no mark that puts them into their caller, and they
// stay so.  Each one calls the raw door for its storage and writes the elements in
// a loop, some hundred bytes of code, so one more call costs little beside them.
template <class T, std::size_t Align = alignof(T), class Marker>
    requires CanMintHeapArray<T, Align, Marker>
[[nodiscard]] HeapArray<T, Marker, Align> mint_heap_array(Marker allocation, HeapCount<T, Align> count,
                                                          std::type_identity_t<T> const& fill) noexcept {
    return HeapArray<T, Marker, Align>{detail::HeapArrayDoor::key(),
                                       detail::fresh_heap_elements_<T, Align, Marker>(allocation, count), fill};
}

// The result of a try mint of a HeapArray: the array, or the reason that the
// door of the allocation door that can fail gave no storage.
template <class T, std::size_t Align = alignof(T), StoragePlace Place = Alloc>
using HeapArrayTake = Result<HeapArray<T, Place, Align>, ::foundation::alloc::AllocError>;

// The try form of mint_heap_array, for a count from data outside the
// program: the array, or the AllocError of the storage (the fallible doors
// of foundation/alloc/Layout.h).  A count of zero gives the empty array.  A
// count whose bytes pass kMaxBlockBytes gives layout_too_large, and a refused
// request gives out_of_memory.  Complexity: one allocation and O(count)
// copies.
template <class T, std::size_t Align = alignof(T), class Marker>
    requires CanMintHeapArray<T, Align, Marker>
[[nodiscard]] HeapArrayTake<T, Align, Marker> try_mint_heap_array(Marker allocation, ElementCount count,
                                                                  T const& fill) noexcept {
    CRUCIBLE_TRY(fresh, (detail::try_fresh_heap_elements_<T, Align, Marker>(allocation, count)));
    return HeapArrayTake<T, Align, Marker>{
        HeapArray<T, Marker, Align>{detail::HeapArrayDoor::key(), std::move(fresh), fill}};
}

// mint_heap_array for a member of an owner whose caller goes on when the host has
// no memory.  After a refusal the note holds the reason, and the array is empty
// (TakeNote of foundation/core/Storage.h).  A note that holds a refusal already gives
// the empty array with no take.  Complexity: one allocation and O(count) copies.
template <class T, std::size_t Align = alignof(T), class Marker>
    requires CanMintHeapArray<T, Align, Marker>
[[nodiscard]] HeapArray<T, Marker, Align> mint_heap_array(Marker allocation, HeapCount<T, Align> count,
                                                          std::type_identity_t<T> const& fill,
                                                          TakeNote& note) noexcept {
    if (note.refusal().is_some())
        return mint_heap_array<T, Align>(allocation, HeapCount<T, Align>::template constant<0>(), fill);
    return try_mint_heap_array<T, Align>(allocation, count.elements(), fill)
        .match([](HeapArray<T, Marker, Align> array) noexcept { return array; },
               [&allocation, &fill, &note](::foundation::alloc::AllocError refusal) noexcept {
                   note.keep(refusal);
                   return mint_heap_array<T, Align>(allocation, HeapCount<T, Align>::template constant<0>(), fill);
               });
}

// count elements at the alignment Align, each built in place from
// init(position), in the order of the positions.  init gives a T with no
// throw, and no element moves after its construction.  Complexity: one
// allocation and O(count) calls of init.
template <class T, std::size_t Align = alignof(T), class Marker, class Init>
    requires CanMintHeapArrayWith<T, Align, Marker, Init>
[[nodiscard]] HeapArray<T, Marker, Align> mint_heap_array_with(Marker allocation, HeapCount<T, Align> count,
                                                               Init init) noexcept {
    ::foundation::linear::lend_kept(init);
    return HeapArray<T, Marker, Align>{detail::HeapArrayDoor::key(), detail::BuildEachTag{},
                                       detail::fresh_heap_elements_<T, Align, Marker>(allocation, count), init};
}

// The try form of mint_heap_array_with, as try_mint_heap_array is the try
// form of mint_heap_array.  init runs only after the storage came.
// Complexity: one allocation and O(count) calls of init.
template <class T, std::size_t Align = alignof(T), class Marker, class Init>
    requires CanMintHeapArrayWith<T, Align, Marker, Init>
[[nodiscard]] HeapArrayTake<T, Align, Marker> try_mint_heap_array_with(Marker allocation, ElementCount count,
                                                                       Init init) noexcept {
    ::foundation::linear::lend_kept(init);
    CRUCIBLE_TRY(fresh, (detail::try_fresh_heap_elements_<T, Align, Marker>(allocation, count)));
    return HeapArrayTake<T, Align, Marker>{
        HeapArray<T, Marker, Align>{detail::HeapArrayDoor::key(), detail::BuildEachTag{}, std::move(fresh), init}};
}

// An init that holds a linear value by value binds to this overload, and a
// writer that holds one to the twin of mint_heap_array_written, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).  The
// try forms have the same twins.
template <class T, std::size_t Align = alignof(T), class Marker, class Init>
    requires StoragePlace<Marker> && LinearBody<Init>
void mint_heap_array_with(Marker allocation, HeapCount<T, Align> count,
                          Init init) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class T, std::size_t Align = alignof(T), class Marker, class Init>
    requires StoragePlace<Marker> && LinearBody<Init>
void try_mint_heap_array_with(Marker allocation, ElementCount count, Init init) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A copy of each element of source at the alignment Align.  A View can hold
// more elements than a layout holds, so a count past the bound ends the
// process before the allocation.  Complexity: one allocation and
// O(source.size()) copies.
template <class T, std::size_t Align = alignof(T), class Marker>
    requires CanMintHeapArray<T, Align, Marker>
[[nodiscard]] HeapArray<T, Marker, Align> mint_heap_array_copy(Marker allocation,
                                                               std::type_identity_t<View<T const>> source) noexcept {
    return HeapArray<T, Marker, Align>{detail::HeapArrayDoor::key(), detail::CopyTag{}, allocation, source};
}

// A copy of each element of source, an array of the same element and alignment,
// whose block comes from the same place.  The count of source is a count of a
// layout (HeapCount::of), so the copy tests no count.  The element and the
// alignment come from source, so a call names no type.  Complexity: one
// allocation and O(source.size()) copies.
template <class T, std::size_t Align = alignof(T), class Marker, OwnerPlace Place>
    requires CanMintHeapArray<T, Align, Marker> && std::same_as<Marker, detail::block_place_t<Place>>
[[nodiscard]] HeapArray<T, Marker, Align> mint_heap_array_copy(Marker allocation,
                                                               HeapArray<T, Place, Align> const& source) noexcept {
    return HeapArray<T, Marker, Align>{detail::HeapArrayDoor::key(), detail::CopyTag{}, allocation, source};
}

// count elements at the alignment Align with zero in each byte.  Each bit
// pattern of T is a value, so each element holds a value.  Complexity: one
// allocation and one write of the bytes.
template <class T, std::size_t Align = alignof(T), class Marker>
    requires CanMintHeapArrayZeroed<T, Align, Marker>
[[nodiscard]] HeapArray<T, Marker, Align> mint_heap_array_zeroed(Marker allocation,
                                                                 HeapCount<T, Align> count) noexcept {
    return HeapArray<T, Marker, Align>{detail::HeapArrayDoor::key(), detail::ZeroTag{},
                                       detail::fresh_heap_elements_<T, Align, Marker>(allocation, count)};
}

// The try form of mint_heap_array_zeroed, as try_mint_heap_array is the try
// form of mint_heap_array.  Complexity: one allocation and one write of the
// bytes.
template <class T, std::size_t Align = alignof(T), class Marker>
    requires CanMintHeapArrayZeroed<T, Align, Marker>
[[nodiscard]] HeapArrayTake<T, Align, Marker> try_mint_heap_array_zeroed(Marker allocation,
                                                                         ElementCount count) noexcept {
    CRUCIBLE_TRY(fresh, (detail::try_fresh_heap_elements_<T, Align, Marker>(allocation, count)));
    return HeapArrayTake<T, Align, Marker>{
        HeapArray<T, Marker, Align>{detail::HeapArrayDoor::key(), detail::ZeroTag{}, std::move(fresh)}};
}

// count elements at the alignment Align that writer(lease) writes through a
// WriteLease, in order.  The lease has no read, so no element is read before
// its write.  A writer that leaves an element with no write, or that gives an
// element past the last one, ends the process, and the array then never
// exists.  Complexity: one allocation and the writes of the writer.
template <class T, std::size_t Align = alignof(T), class Marker, class Writer>
    requires CanMintHeapArrayWritten<T, Align, Marker, Writer>
[[nodiscard]] HeapArray<T, Marker, Align> mint_heap_array_written(Marker allocation, HeapCount<T, Align> count,
                                                                  Writer writer) noexcept {
    ::foundation::linear::lend_kept(writer);
    return HeapArray<T, Marker, Align>{detail::HeapArrayDoor::key(), detail::WriteTag{},
                                       detail::fresh_heap_elements_<T, Align, Marker>(allocation, count), writer};
}

// The try form of mint_heap_array_written, as try_mint_heap_array is the try
// form of mint_heap_array.  The writer runs only after the storage came, and
// a writer that leaves an element with no write still ends the process.
// Complexity: one allocation and the writes of the writer.
template <class T, std::size_t Align = alignof(T), class Marker, class Writer>
    requires CanMintHeapArrayWritten<T, Align, Marker, Writer>
[[nodiscard]] HeapArrayTake<T, Align, Marker> try_mint_heap_array_written(Marker allocation, ElementCount count,
                                                                          Writer writer) noexcept {
    ::foundation::linear::lend_kept(writer);
    CRUCIBLE_TRY(fresh, (detail::try_fresh_heap_elements_<T, Align, Marker>(allocation, count)));
    return HeapArrayTake<T, Align, Marker>{
        HeapArray<T, Marker, Align>{detail::HeapArrayDoor::key(), detail::WriteTag{}, std::move(fresh), writer}};
}

template <class T, std::size_t Align = alignof(T), class Marker, class Writer>
    requires StoragePlace<Marker> && LinearBody<Writer>
void mint_heap_array_written(Marker allocation, HeapCount<T, Align> count,
                             Writer writer) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class T, std::size_t Align = alignof(T), class Marker, class Writer>
    requires StoragePlace<Marker> && LinearBody<Writer>
void try_mint_heap_array_written(Marker allocation, ElementCount count,
                                 Writer writer) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A writer that can store a borrow outside the call binds to this overload,
// so the refusal gives its reason (StoringBody of
// foundation/core/DoorGates.h).
template <class T, std::size_t Align = alignof(T), class Marker, class Writer>
    requires StoragePlace<Marker> && ::foundation::linear::LentNothrowCall<Writer&, WriteLease<T>&>
              && StoringBody<Writer>
void mint_heap_array_written(Marker allocation, HeapCount<T, Align> count,
                             Writer writer) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
template <class T, std::size_t Align = alignof(T), class Marker, class Writer>
    requires StoragePlace<Marker> && ::foundation::linear::LentNothrowCall<Writer&, WriteLease<T>&>
              && StoringBody<Writer>
void try_mint_heap_array_written(Marker allocation, ElementCount count,
                                 Writer writer) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// An element whose lifetime starts over its bytes, and that the byte doors
// refuse, has no WriteLease.  It binds to this overload, so the refusal gives
// its reason (foundation/core/CopyElement.h).
template <class T, std::size_t Align = alignof(T), class Marker, class Writer, CopyKind Kind = copy_kind_v<T>>
    requires StoragePlace<Marker> && ::foundation::lifetime::ImplicitLifetimeThroughout<T>
              && (Kind != CopyKind::byte_copy)
void mint_heap_array_written(Marker allocation, HeapCount<T, Align> count,
                             Writer writer) = delete(CRUCIBLE_COPY_ELEMENT_REFUSAL);
template <class T, std::size_t Align = alignof(T), class Marker, class Writer, CopyKind Kind = copy_kind_v<T>>
    requires StoragePlace<Marker> && ::foundation::lifetime::ImplicitLifetimeThroughout<T>
              && (Kind != CopyKind::byte_copy)
void try_mint_heap_array_written(Marker allocation, ElementCount count,
                                 Writer writer) = delete(CRUCIBLE_COPY_ELEMENT_REFUSAL);

// MaskedArray

namespace detail {

// The largest count of a MaskedArray.  A slot below the count plus a probe
// step below the count then fits in 32 bits.
inline constexpr std::size_t masked_array_max_count = std::size_t{1} << 31;

}  // namespace detail

// A count of the elements of a MaskedArray: a power of two from 1 to
// kMostElements, 2^31 (the masked count).  mint_masked_array takes one, so
// the mint builds the mask of the array with no check.  A door checks a
// number one time, at its boundary, with check, or it takes a constant that a
// constraint holds, with constant<Count>(), so no other code tests the count
// again.  The count names no element type, so one count serves each array of
// one capacity.  The mint admits only an element whose layout holds
// kMostElements slots (detail::MaskedLayoutShape), so each count fits each
// array that it can mint.
//
// A count holds a byte_seal of foundation/ByteSeal.h, as a SlotCount of
// foundation/alloc/Layout.h does, so a call passes it in a register and
// std::bit_cast builds none.  Zero is the niche of an Option of a count, so
// such an Option is one word.
class MaskedCount final {
public:
    // The most elements of a count.
    static constexpr std::size_t kMostElements = detail::masked_array_max_count;

    constexpr MaskedCount(MaskedCount const&) noexcept = default;
    constexpr MaskedCount(MaskedCount&&) noexcept = default;
    constexpr MaskedCount& operator=(MaskedCount const&) noexcept = default;
    constexpr MaskedCount& operator=(MaskedCount&&) noexcept = default;
    ~MaskedCount() = default;

    // The count of raw elements, or none for zero, for a count that is no
    // power of two, and for a count past kMostElements: the boundary of a
    // number from outside the count.  An Option<MaskedCount>, whose body
    // comes after the class, because the Option reads the niche of the
    // complete class.  Complexity: a constant count of steps.
    [[nodiscard]] static constexpr auto check(std::size_t raw) noexcept;

    // The count of the constant Count, which the constraint holds to a power
    // of two from 1 to kMostElements.  Complexity: none at run time.
    template <std::size_t Count>
        requires(Count >= 1 && (Count & (Count - 1)) == 0 && Count <= kMostElements)
    [[nodiscard]] static consteval MaskedCount constant() noexcept {
        return MaskedCount{Count};
    }

    // The count.  check and constant build only a count from 1 to
    // kMostElements, so the read states that bound to the optimizer, and a
    // test of a caller against the bound folds away, such as the check of
    // the slot count of the mint.  The niche value is no count, and no door
    // reads it through raw().
    [[nodiscard]] constexpr std::size_t raw() const noexcept {
        std::size_t const count = count_;
        // The private constructor and its two doors prove the bound.
        if (count - 1 >= kMostElements) assume_unreachable();
        return count;
    }

    // The mask of a key: the count less one, which keeps each masked key
    // below the count.
    [[nodiscard]] constexpr std::size_t mask() const noexcept { return count_ - 1; }

    [[nodiscard]] constexpr bool operator==(MaskedCount const& other) const noexcept { return count_ == other.count_; }

    // The niche of an Option of a count (the niche protocol of
    // foundation/core/Choice.h): zero, which no count holds.
    [[nodiscard]] static constexpr MaskedCount niche_empty(niche_key<MaskedCount> const& /*key*/) noexcept {
        return MaskedCount{std::size_t{0}};
    }
    [[nodiscard]] constexpr bool is_niche_empty(niche_key<MaskedCount> const& /*key*/) const noexcept {
        return count_ == 0;
    }

private:
    constexpr explicit MaskedCount(std::size_t count) noexcept : count_{count} {}

    std::size_t count_{1};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

constexpr auto MaskedCount::check(std::size_t raw) noexcept {
    using Checked = Option<MaskedCount>;
    // A raw count of zero wraps to the top of std::size_t, so one compare
    // refuses zero and each count past kMostElements, and a second test
    // refuses a count that is no power of two.
    if (raw - 1 >= kMostElements || (raw & (raw - 1)) != 0) return Checked{none};
    return Checked::some(MaskedCount{raw});
}

namespace detail {

// An element of a MaskedArray at the alignment Align: the most elements of a
// masked count fit one layout, so the storage of each count is a layout
// with no check.  Each element of at most 256 bytes passes, at an alignment
// of up to a page, and an element of 512 bytes passes only at the alignment
// 1, because the round-up room of a larger alignment takes the last slot.
template <class T, std::size_t Align>
concept MaskedLayoutShape = HeapArrayAlignment<T, Align> && ::foundation::alloc::SlotLayoutShape<T, Align>
                         && ::foundation::alloc::kMostLayoutObjects<T, Align> >= MaskedCount::kMostElements;

}  // namespace detail

// The arguments of mint_masked_array: an element that its default
// constructor builds with no throw, an alignment of the storage at which
// each masked count fits a layout, and the allocation capability.  The mint
// copies no element, so an element that does not copy or move, such as a
// class of Atomic cells, passes.
template <class T, std::size_t Align, class Marker>
concept CanMintMaskedArray = OwnedElement<T> && detail::MaskedLayoutShape<T, Align> && StoragePlace<Marker>
                          && std::is_nothrow_default_constructible_v<T>;

// An open-addressing table on the heap: a count of elements that is a power
// of two, at the alignment Align.  at_masked(key) reads the element at
// key & (count - 1) with no check, because the mask keeps each key below the
// count.  A probe loop adds its step to the key, and the mask wraps it.
//
// The array owns its storage alone.  A move gives the storage to the target
// and leaves the source empty, and the destructor ends each element and gives
// the storage back.  The array has no public default constructor, so a caller
// holds an empty array only after a move.  An array that is absent until its
// first use is an Option of it, or of a class of the arrays that share its
// state.  The emptied state is the empty value of such an Option, so the
// Option takes no byte more than the array (the emptied niche of
// foundation/core/Owner.h).  The one other holder of an empty array is the
// holder Keyed, which is empty after take() and before its first replace.
//
// An empty array holds no storage and the mask zero.  at_masked of an empty
// array reads the element at the address zero, which faults for an element
// in the null page (the null page of foundation/Platform.h), and each other
// element ends the process through fatal() before the read.  So no read of an
// empty array passes.  The array owns its elements alone, so it moves between
// threads as its element does (foundation/Transfer.h).
template <class T, OwnerPlace Place, std::size_t Align>
    requires OwnedElement<T> && detail::HeapArrayAlignment<T, Align>
class [[nodiscard]][[= ::foundation::linear::linear_when<::foundation::linear::is_linear_type(^^T)>]]
                   [[= ::foundation::transfer::by_arguments{}]] MaskedArray final
    : public RunReadVerbs<MaskedArray<T, Place, Align>, T, dynamic_extent, dynamic_extent, ReadVerbSet::view_alone>,
      public OwnerCore<detail::owner::MaskedArrayState<T, Align, detail::block_place_t<Place>>,
                       MaskedArray<T, Place, Align>> {
    using State = detail::owner::MaskedArrayState<T, Align, detail::block_place_t<Place>>;
    using Fresh = FreshHeapElements<T, Align, detail::block_place_t<Place>>;
    using Core = OwnerCore<State, MaskedArray>;
    // The proof of a take that the mint holds the token of the place.
    using Right = detail::PlaceRight<typename State::facts::place>;
    // The key of the run, for the frame door frame_run_, a friend.
    using Core::run_key_;

    // Starts count elements in new storage from their default constructor, and takes the
    // storage.  Complexity: O(count) constructions.
    CRUCIBLE_INLINE void build_elements_(T* first, MaskedCount count) noexcept {
        std::size_t const elements = count.raw();
        for (std::size_t position = 0; position != elements; ++position) {
            ::new(static_cast<void*>(first + position)) T();
        }
        this->state_ = State{first, count.mask()};
    }

    // The read verb view comes from the base RunReadVerbs, as the row of the
    // lend table names it: a MaskedArray gives no cursor and no get, and its
    // own read at_masked(key) below reads one element.  The empty base stands
    // first, and the array stays a bare owner (BareOwner of
    // foundation/core/Owner.h).
    using Reads = RunReadVerbs<MaskedArray, T, dynamic_extent, dynamic_extent, ReadVerbSet::view_alone>;

    // The View of the const elements, which view() of the base gives.  The
    // mint bounds the count and gives storage for each count, so the View
    // comes through the key of an owner on the core, with no check.  A write
    // takes with_masked for one element, or the frame door with_mut for the
    // run.
    [[nodiscard]] friend constexpr View<T const> read_run_(RunReadKey const& /*key*/,
                                                           MaskedArray const& array CRUCIBLE_LIFETIMEBOUND) noexcept {
        return View<T const>{array.run_key_(), array.state_.first, State::count_of(array.state_)};
    }
    friend void read_run_(RunReadKey const& key, MaskedArray const&& array) =
        delete("the run of a temporary array ends with the full expression: name the array first");

    // The first element.  A moved-from array holds no storage, and so does the
    // empty array of a holder Keyed.  The use-after-move guard refuses a use
    // of a moved-from local that it can see.  A read that slips past it,
    // through a second name, has the mask zero, so it reads the element at
    // the address zero.  For an element in the null page (reads_fault_at_null
    // of foundation/core/Ref.h), that read faults, so the door tests no
    // address.  For an empty class and an element of more bytes than the
    // page, each build tests the storage here.
    [[nodiscard]] constexpr T* held_() const noexcept {
        if constexpr (!detail::reads_fault_at_null<T>) {
            if (this->state_.first == nullptr) [[unlikely]] {
                fatal("an element of a MaskedArray that holds no storage: the array was moved from, or its holder "
                      "is empty");
            }
        }
        return this->state_.first;
    }

    template <class Element, class Owner, class Slot>
        requires HeapUpdatableElement<Element>
    friend class detail::HeapUpdateFrame;

    // The body of exchange_masked, and its fatal exit for an element that put
    // a value into this array while the exchange moved an element.
    friend class detail::HeapSlotExchange<MaskedArray>;
    [[noreturn]] CRUCIBLE_INLINE static void report_changed_() noexcept { detail::report_masked_array_changed_(); }

    // The slot at key & (count - 1) for the frame of update_masked, before and
    // after its body, through the storage and the mask of this time.
    [[nodiscard]] constexpr T& slot_of_update_(std::uint64_t key) noexcept { return held_()[key & this->state_.mask]; }

    template <class HeldOwner, class Brand>
    friend class Keyed;

    // The empty array: no element and no storage.  Its one caller is the
    // default holder Keyed, whose doors are the only reach of the array, and
    // which is empty after take() in the same way.
    constexpr MaskedArray() noexcept = default;

    // The slot door: body gets the element at key & (count - 1) in place, as
    // T&, for the time of the call, and the door gives the result of body.
    // Its one caller is the holder Keyed, whose gate keeps each body away
    // from a second door of the holder.  The body is the body of the element
    // door, with no forced inline, so a door of the holder has the code of
    // that door.  The result borrows only from calls.  An empty array ends the
    // process, as at_masked does.  Complexity: O(1), and the cost of body.
    template <class Body>
        requires ::foundation::linear::LentCall<Body, T&>
              && BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body, T&>> && FrameGates<Body>
    constexpr ::foundation::linear::lent_result_t<Body, T&>
    lend_masked_slot_(std::uint64_t key, Body&& body) & noexcept(::foundation::linear::LentNothrowCall<Body, T&>) {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), held_()[key & this->state_.mask]);
    }

public:
    using element_type = T;

    // The empty value of an Option of a MaskedArray: no element and no
    // storage, with the key that only the storage of an Option builds (the
    // emptied niche of foundation/core/Owner.h).
    constexpr explicit MaskedArray(emptied_key<MaskedArray> const& /*key*/) noexcept {}

    // True when the array holds no storage: the empty value of an Option of a
    // MaskedArray, with the key that only the storage of an Option builds.
    // The test is the statement of the state on the state of this array.
    [[nodiscard]] constexpr bool is_emptied(emptied_key<MaskedArray> const& /*key*/) const noexcept {
        return State::is_emptied(this->state_);
    }

    // count elements from their default constructor, in new storage at the
    // alignment Align, with the key that only HeapArrayDoor builds.  The
    // count is a power of two from 1 to its most elements (MaskedCount), so
    // the mask keeps each key below the count, with no check here.  The mint
    // admits only an element whose layout holds the most elements of a count
    // (detail::MaskedLayoutShape), and the count states its bound to the
    // optimizer, so the check of the slot count folds away and the layout
    // comes with no test.  Complexity: one allocation and O(count)
    // constructions.
    [[nodiscard]] explicit MaskedArray(detail::HeapArrayKey const& /*key*/, Right const& right,
                                       MaskedCount count) noexcept
        requires std::is_nothrow_default_constructible_v<T>
    {
        std::size_t const elements = count.raw();
        ::foundation::alloc::SlotCount<T, Align> const slots =
            ::foundation::alloc::SlotCount<T, Align>::check(elements).expect(
                "a masked count fits each layout that the mint of a MaskedArray admits");
        build_elements_(detail::take_storage_<typename State::facts>(right, slots), count);
    }

    // The same elements in the storage that the try mint took, which holds count
    // elements.  Complexity: O(count) constructions.
    [[nodiscard]] explicit MaskedArray(detail::HeapArrayKey const& /*key*/, Fresh&& fresh, MaskedCount count) noexcept
        requires std::is_nothrow_default_constructible_v<T>
    {
        build_elements_(std::move(fresh).take_storage(), count);
    }

    // The core of foundation/core/Owner.h gives the moves and the end of an
    // array.  The assignment ends each element that this array holds after
    // it takes other, so other can live in one of those elements.  The
    // assignment drops the elements, so an array of a linear element has
    // none.
    [[nodiscard]] constexpr MaskedArray(MaskedArray&&) noexcept
        requires(!StayingPlace<Place>)
    = default;
    constexpr MaskedArray& operator=(MaskedArray&&) noexcept
        requires(DroppablePayload<T> && !StayingPlace<Place>)
    = default;
    MaskedArray& operator=(MaskedArray&&)
        requires(!DroppablePayload<T>)
    = delete("an assignment drops the elements that the MaskedArray holds, and a linear element must not be dropped: "
             "build a new MaskedArray instead");

    MaskedArray(MaskedArray const&) =
        delete("a MaskedArray owns its storage alone: a copy would free the storage two times");
    MaskedArray& operator=(MaskedArray const&) =
        delete("a MaskedArray owns its storage alone: a copy would free the storage two times");

    CRUCIBLE_OWNER_OF_A_MEMBER(MaskedArray, MaskedArray<T, End, Align>);

    // The count of the elements: the mask and one, or zero for an array that
    // holds no storage.  One add and one test, with no branch.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return State::count_of(this->state_); }

    // The run of the elements for the frame door with_mut, with the key of a
    // frame, as for a HeapArray.
    [[nodiscard]] friend constexpr View<T> frame_run_(detail::FrameKey const& /*key*/, MaskedArray& array) noexcept {
        return View<T>{MaskedArray::run_key_(), array.state_.first, State::count_of(array.state_)};
    }

    // The lend of the run to the free frame door with_mut, as for a HeapArray.
    template <class Lend>
    friend constexpr decltype(auto) lend_frame_run_(detail::FrameKey const& key, MaskedArray& array,
                                                    Lend&& lend) noexcept {
        return ::foundation::linear::call_lent(static_cast<Lend&&>(lend), frame_run_(key, array));
    }

    // The const element at key & (count - 1), with no check of the key.  The
    // count is a power of two, so each masked key is below it.  An empty
    // array holds no storage, and each build tests that case here: one test
    // and one branch to a cold call.  Complexity: O(1).
    [[nodiscard]] constexpr T const& at_masked(std::uint64_t key) const& noexcept {
        return held_()[key & this->state_.mask];
    }
    void at_masked(std::uint64_t) && = delete("an element of a temporary MaskedArray dangles at the end of the full "
                                              "expression");
    void at_masked(std::uint64_t) const&& = delete("an element of a temporary MaskedArray dangles at the end of the "
                                                   "full expression");

    // The Ref of the element at key & (count - 1), for an element that two
    // threads can write at the same time (Synchronized of
    // foundation/Transfer.h), such as a class of Atomic cells.  A second name of
    // such an element is correct, so the door needs no frame.  It takes no body,
    // so no local of a body can go into the element.  The Ref has the fresh
    // brand of its call.  It is a borrow of the array, and the plugin rule
    // view-escape refuses a use of it after another storage takes the place of
    // this one.  An empty array ends the process, as at_masked does.
    // Complexity: O(1).
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0) && ::foundation::transfer::Synchronized<T>
    [[nodiscard]] constexpr Ref<T, ::foundation::brand::undeducible_brand_t<Fresh>>
    ref_masked(std::uint64_t key) & noexcept {
        return ArrayRefDoor::lend_<Fresh>(held_()[key & this->state_.mask]);
    }
    void ref_masked(std::uint64_t) &
        requires(!::foundation::transfer::Synchronized<T>)
    = delete("a MaskedArray gives a Ref of an element only when two threads can write the element (Synchronized), "
             "because a second Ref can name the same element: call set_masked, exchange_masked or "
             "update_masked(key, body)");
    void ref_masked(std::uint64_t) && = delete("an element of a temporary MaskedArray dangles at the end of the full "
                                               "expression");

    // The element door of a masked key (the element door): body gets the
    // element at key & (count - 1) in place, as T&, for the time of the call,
    // and the door gives the result of body.  The mask keeps each key below
    // the count, so the door has no none arm.  The result borrows only from calls, so
    // no reference to the element leaves the door.  A const array gives a
    // const element.  The door writes no state of the array, so two threads
    // can call it on one shared array.  The door that is not const takes only
    // an element that is safe for concurrent writes (Synchronized of
    // foundation/Transfer.h), such as a class of Atomic cells.  Another name
    // of the array, such as a capture of the body, could replace the storage
    // while the body holds a plain element.  So a plain element takes
    // set_masked, exchange_masked or update_masked, or the holder Keyed
    // (foundation/core/Keyed.h).  An empty array ends
    // the process, as at_masked does.  Complexity: O(1), and the cost of body.
    template <class Body>
        requires ::foundation::transfer::Synchronized<T> && LentElement<T> && ::foundation::linear::LentCall<Body, T&>
              && BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body, T&>> && FrameGates<Body>
    [[= ::foundation::linear::borrow_match{}]] constexpr ::foundation::linear::lent_result_t<Body, T&>
        with_masked(std::uint64_t key, Body&& body) & noexcept(::foundation::linear::LentNothrowCall<Body, T&>) {
        return ::foundation::core::call_arm(*this, static_cast<Body&&>(body), held_()[key & this->state_.mask]);
    }
    template <class Body>
        requires(!::foundation::transfer::Synchronized<T>)
                 && ::foundation::linear::LentCall<Body, T&> && (!::foundation::linear::LentCall<Body, T const&>)
    void with_masked(std::uint64_t key, Body&& body) & =
        delete("a MaskedArray lends an element that a body writes in place only when two threads can write the element "
               "(Synchronized), because another name of the array could replace its storage while the body holds the "
               "element: call set_masked, exchange_masked or update_masked(key, body), or hold the array in a "
               "holder Keyed (foundation/core/Keyed.h) and call with_masked(key, body)");
    template <class Body>
        requires ::foundation::linear::LentCall<Body, T const&>
              && BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<Body, T const&>> && FrameGates<Body>
    [[= ::foundation::linear::borrow_match{}]] constexpr ::foundation::linear::lent_result_t<Body, T const&>
        with_masked(std::uint64_t key,
                    Body&& body) const& noexcept(::foundation::linear::LentNothrowCall<Body, T const&>) {
        return ::foundation::core::call_arm(*this, static_cast<Body&&>(body),
                                            static_cast<T const*>(held_())[key & this->state_.mask]);
    }
    template <class Body>
        requires ::foundation::transfer::Synchronized<T> && LinearElementBody<Body, T>
    void with_masked(std::uint64_t key, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires LinearElementBody<Body, T const>
    void with_masked(std::uint64_t key, Body&& body) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires ::foundation::transfer::Synchronized<T> && StoringElementBody<Body, T>
    void with_masked(std::uint64_t key, Body&& body) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
        requires StoringElementBody<Body, T const>
    void with_masked(std::uint64_t key, Body&& body) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
    void with_masked(std::uint64_t key, Body&& body) && =
        delete("a frame door of a temporary MaskedArray lends an element of storage that the full expression frees");
    template <class Body>
    void with_masked(std::uint64_t key, Body&& body) const&& =
        delete("a frame door of a temporary MaskedArray lends an element of storage that the full expression frees");

    // Moves value into the element at key & (count - 1), and gives back the
    // element that it held.  The door takes no body.  The move and the
    // assignment of an element with code can reach the array through a second
    // name (the code of an element of foundation/core/Owner.h), so the array
    // holds no storage while they run, and a value that they put into it ends
    // the process.  An element whose move and end run no code of a caller
    // (MoveRunsCode) moves in place, in the form of exchange of a HeapArray.
    // An empty array ends the process, as at_masked does.  The door inlines,
    // because the value doors run in the loops of each op.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE constexpr T exchange_masked(std::uint64_t key, T value) & noexcept
        requires std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T>
    {
        static_cast<void>(held_());
        return detail::HeapSlotExchange<MaskedArray>::run_(*this, key & this->state_.mask, static_cast<T&&>(value));
    }
    void exchange_masked(std::uint64_t key, T value) && =
        delete("an exchange in a temporary MaskedArray writes storage that the full expression frees");
    void exchange_masked(std::uint64_t key,
                         T value) const& = delete("a const MaskedArray has no writer of its elements");

    // The value doors of one element: set_masked puts value at key & (count -
    // 1) and ends the old element, through exchange_masked.  The door takes
    // the value as an argument, so no code of the caller runs while it writes.
    // Complexity: O(1), and the cost of the move and of the end.
    CRUCIBLE_INLINE constexpr void set_masked(std::uint64_t key, T const& value) & noexcept
        requires std::is_nothrow_copy_constructible_v<T> && std::is_nothrow_move_constructible_v<T>
              && std::is_nothrow_move_assignable_v<T> && DroppablePayload<T>
    {
        static_cast<void>(exchange_masked(key, T(value)));
    }
    CRUCIBLE_INLINE constexpr void set_masked(std::uint64_t key, T&& value) & noexcept
        requires std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T> && DroppablePayload<T>
    {
        static_cast<void>(exchange_masked(key, static_cast<T&&>(value)));
    }
    void set_masked(std::uint64_t key, T value) && =
        delete("a set in a temporary MaskedArray writes storage that the full expression frees");
    void set_masked(std::uint64_t key, T value) const& = delete("a const MaskedArray has no writer of its elements");

    // The update door of one element: body gets a copy of the element at
    // key & (count - 1), and then the door puts the copy in the place of the
    // element (detail::HeapUpdateFrame).  No reference into the storage lives
    // while body runs, so a second door of the array finds whole elements.
    // Such a door can replace the storage, so the frame finds the slot again
    // after body, through the mask of that time.  The door gives the result of
    // body, which borrows only from calls.  A nested update or a nested set of the same
    // element loses its write: a wrong value and no memory error, which a
    // build with the test oracles ends.  The element is trivially copyable, as
    // for update of a HeapArray.  An empty array ends the process, as
    // at_masked does.  Complexity: O(1), and the cost of body, of one copy and
    // of one move.
    template <class Body>
        requires HeapUpdatableElement<T> && LentElement<T> && ::foundation::linear::LentCall<Body, T&>
              && BorrowsOnlyFromCalls<detail::body_result_t<Body, T&>> && FrameGates<Body>
    [[= ::foundation::linear::borrow_match{}]] CRUCIBLE_INLINE constexpr auto
        update_masked(std::uint64_t key, Body&& body) & noexcept(::foundation::linear::LentNothrowCall<Body, T&>) {
        ::foundation::core::admit_arm(*this, body);
        ::foundation::linear::lend_kept(body);
        detail::HeapUpdateFrame<T, MaskedArray, std::uint64_t> frame{*this, key, slot_of_update_(key)};
        return frame.run(static_cast<Body&&>(body));
    }
    template <class Body>
        requires LinearElementBody<Body, T>
    void update_masked(std::uint64_t key, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires HeapUpdatableElement<T> && StoringElementBody<Body, T>
    void update_masked(std::uint64_t key, Body&& body) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
        requires UpdatableElement<T> && (!std::is_trivially_copyable_v<T>)
                  && ::foundation::linear::LentCall<Body, T&> && ArmsHoldNoLinearValue<Body>
    void update_masked(std::uint64_t key, Body&& body) & = delete(
        "update_masked copies the element out of the storage and puts it back while the array holds the storage, and "
        "code of the copy or of the assignment could free the storage: take a trivially copyable element, or take "
        "exchange_masked or set_masked");
    template <class Body>
        requires(!CopiedOutElement<T>) && ::foundation::linear::LentCall<Body, T&> && ArmsHoldNoLinearValue<Body>
    void update_masked(std::uint64_t key, Body&& body) & = delete(
        "update_masked gives the body a copy of the element and moves the copy back, so the element copies and moves "
        "with no throw: take an element that does not copy with exchange_masked");
    template <class Body>
        requires CopiedOutElement<T> && (!PutBackElement<T>)
                  && ::foundation::linear::LentCall<Body, T&> && ArmsHoldNoLinearValue<Body>
    void update_masked(std::uint64_t key, Body&& body) & = delete(
        "update_masked of an element with no nothrow assignment ends the element in its slot and starts the copy "
        "there, so the move and the end of the element run no code: give the element a nothrow assignment, or take "
        "exchange_masked");
    template <class Body>
    void update_masked(std::uint64_t key, Body&& body) && =
        delete("an update in a temporary MaskedArray writes storage that the full expression frees");
    template <class Body>
    void update_masked(std::uint64_t key,
                       Body&& body) const& = delete("a const MaskedArray has no writer of its elements");
};

// The one door of a MaskedArray: count elements from their default
// constructor, at the alignment Align, in new storage of the allocation
// door.  The count is a MaskedCount, a power of two that its boundary
// checked, so the mint tests no count.  The allocation capability comes
// first, so each allocation shows at its call.  The allocation door ends the
// process when the memory is exhausted, as it does for mint_heap_array.
// Complexity: one allocation and O(count) constructions.
template <class T, std::size_t Align = alignof(T), class Marker>
    requires CanMintMaskedArray<T, Align, Marker>
[[nodiscard]] MaskedArray<T, Marker, Align> mint_masked_array(Marker allocation, MaskedCount count) noexcept {
    return MaskedArray<T, Marker, Align>{detail::HeapArrayDoor::key(), allocation, count};
}

// The result of a try mint of a MaskedArray: the array, or the reason that the door of
// the allocation door that can fail gave no storage.
template <class T, std::size_t Align = alignof(T), StoragePlace Place = Alloc>
using MaskedArrayTake = Result<MaskedArray<T, Place, Align>, ::foundation::alloc::AllocError>;

// The try form of mint_masked_array, for an owner that goes on when the host has no
// memory (the fallible doors of foundation/alloc/Layout.h).  The elements start only
// after the storage came.  Complexity: one allocation and O(count) constructions.
template <class T, std::size_t Align = alignof(T), class Marker>
    requires CanMintMaskedArray<T, Align, Marker>
[[nodiscard]] MaskedArrayTake<T, Align, Marker> try_mint_masked_array(Marker allocation, MaskedCount count) noexcept {
    CRUCIBLE_TRY(fresh, (detail::try_fresh_heap_elements_<T, Align, Marker>(allocation, ElementCount{count.raw()})));
    return MaskedArrayTake<T, Align, Marker>{
        MaskedArray<T, Marker, Align>{detail::HeapArrayDoor::key(), std::move(fresh), count}};
}

// A plain count of elements is no masked count, so this twin gives the
// reason.
template <class T, std::size_t Align = alignof(T), class Marker>
    requires CanMintMaskedArray<T, Align, Marker>
void mint_masked_array(Marker allocation, ElementCount elements) =
    delete("mint_masked_array takes a MaskedCount: check a count at its boundary with MaskedCount::check, or name a "
           "constant with MaskedCount::constant<Count>()");
template <class T, std::size_t Align = alignof(T), class Marker>
    requires CanMintMaskedArray<T, Align, Marker>
void try_mint_masked_array(Marker allocation, ElementCount elements) =
    delete("try_mint_masked_array takes a MaskedCount: check a count at its boundary with MaskedCount::check, or name "
           "a constant with MaskedCount::constant<Count>()");

// Frame doors

// The free frame door of an owner that moves (MovedFrameOwner): a HeapArray, a
// MaskedArray, a FixedList or a SmallList.  The owner moves into the frame,
// body gets the ViewMut of its elements, and the door gives the owner back:
// alone for a body that gives void, and after the result in a Record for each
// other body.  The owner lends its run through lend_frame_run_ for the time of
// the body, and no code outside the frame can reach the owner in that time.
// The body runs before the Record moves the owner, because a braced list runs
// its parts in order.  The pack refuses each explicit argument, so no caller
// names the brand of the frame.  The door gives back the held owner of a void
// body by its name, so the compiler can build it in the place of the result.
// A HeapArray and a MaskedArray move a pointer and a count, and a SmallList
// moves its state and steps its lend count two times.  A FixedList holds its
// elements inline, so the door moves size() elements in, and out again into
// the Record of a result.  Complexity: O(1) for each owner but a FixedList,
// O(size()) for a FixedList, and the cost of the body.
template <class... Refused, class Owner, class Body, ::foundation::brand::IsBrand Fresh>
    requires NamesNoArgument<Refused...> && MovedOwner<Owner> && MovedFrameOwner<Owner>
          && FrameBody<Body, typename Owner::element_type, Fresh>
[[nodiscard]] constexpr scope_result_t<Fresh, detail::moved_frame_return_t<Body, Owner, Fresh>>
with_mut(Owner&& owner, Body&& body) noexcept {
    using T = typename Owner::element_type;
    using Given = detail::body_result_t<Body&&, ViewMut<T, Fresh>>;
    Owner held{static_cast<Owner&&>(owner)};
    if constexpr (std::is_void_v<Given>) {
        lend_frame_run_(ArrayFrameKeyDoor::key_(), held, [&body](View<T> run) noexcept {
            ::foundation::linear::call_lent(static_cast<Body&&>(body),
                                            ViewMut<T, Fresh>{ArrayFrameKeyDoor::key_(), run});
        });
        return held;
    } else {
        return detail::frame_return_t<Given, Owner>{
            lend_frame_run_(ArrayFrameKeyDoor::key_(), held,
                            [&body](View<T> run) noexcept -> std::remove_cv_t<Given> {
                                return ::foundation::linear::call_lent(
                                    static_cast<Body&&>(body), ViewMut<T, Fresh>{ArrayFrameKeyDoor::key_(), run});
                            }),
            static_cast<Owner&&>(held)};
    }
}

// A body that is no frame callable binds to this overload, the refused twin
// (FrameBody of foundation/core/Region.h), so the refusal gives its reason.
template <class... Refused, class Owner, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...> && MovedOwner<Owner> && MovedFrameOwner<Owner> && FrameGates<Body>
void with_mut(Owner&& owner, Body&& body) = delete(CRUCIBLE_FRAME_BODY_REFUSAL);
template <class... Refused, class Owner, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...> && MovedOwner<Owner> && MovedFrameOwner<Owner>
              && LinearFrameBody<Body, typename Owner::element_type, Fresh>
void with_mut(Owner&& owner, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
// A body that stores a borrow outside the frame binds to this overload, so
// the refusal gives its reason (StoringFrameBody of foundation/core/Region.h).
template <class... Refused, class Owner, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires NamesNoArgument<Refused...> && MovedOwner<Owner> && MovedFrameOwner<Owner>
              && StoringFrameBody<Body, typename Owner::element_type, Fresh>
void with_mut(Owner&& owner, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// An owner that lends its run and does not own it alone binds to this
// overload, by each form of its argument, so the refusal gives its reason
// (OwnsLentRun).
template <class Owner, class Body>
    requires LendsFrameRun<std::remove_cvref_t<Owner>> && (!OwnsLentRun<std::remove_cvref_t<Owner>>)
void with_mut(Owner&& owner, Body&& body) =
    delete("the free frame door takes an owner that owns its run alone (OwnsLentRun of foundation/core/Array.h): "
           "an owner that holds a borrow, or that copies an address, lets a second owner name its run, and two "
           "frames then give one run two brands.  Hold the run in place or on the core of foundation/core/Owner.h, "
           "keep no borrow in the owner, and delete its copy");

// A named owner stays with the caller while the body runs, so the body could
// read or write it beside the ViewMut through a capture, or append to a
// SmallList and move the elements of the ViewMut.  This twin refuses a named
// owner and a const one, which cannot move into the frame.
template <class Owner, class Body>
    requires(std::is_lvalue_reference_v<Owner> || std::is_const_v<std::remove_reference_t<Owner>>)
             && MovedFrameOwner<std::remove_cvref_t<Owner>>
void with_mut(Owner&& owner, Body&& body) = delete(CRUCIBLE_NAMED_OWNER_REFUSAL);

// An owner that ends with its holder does not move into the frame.  Write through its own
// doors.  Or hold an owner of a function in a Keyed, which never moves and needs no word,
// and whose frame takes no owner.
template <class Owner, class Body>
    requires LendsFrameRun<std::remove_cvref_t<Owner>> && OwnsLentRun<std::remove_cvref_t<Owner>>
              && TakesWholeMove<std::remove_cvref_t<Owner>>
void with_mut(Owner&& owner, Body&& body) = delete(CRUCIBLE_BLOCK_STAYS_REFUSAL);

}  // namespace foundation::core

namespace foundation::lifetime {

namespace detail {

// start_as_array over bytes that the base wrote itself, for an element that
// does not hold a value for each bit pattern, such as a bool or a pointer.
// The caller proves that the bytes hold a value of each element: the base
// stored a T there, or it zeroed the bytes and its concept asks that zero bytes
// are a value of T.  The checks are those of start_as_array below.
template <ImplicitLifetimeThroughout T, typename Storage>
    requires(!std::is_volatile_v<Storage> && ::foundation::core::ViewElement<element_for_storage_t<Storage, T>>)
[[nodiscard]] CRUCIBLE_INLINE element_for_storage_t<Storage, T>* start_over_own_bytes_(Storage* storage,
                                                                                       std::size_t count) noexcept {
    using Element = element_for_storage_t<Storage, T>;
    CRUCIBLE_FATAL_INVARIANT((__builtin_bit_cast(std::uintptr_t, storage) & (alignof(Element) - 1)) == 0);
    CRUCIBLE_FATAL_INVARIANT(count <= ::foundation::core::max_view_count(sizeof(Element)));
    CRUCIBLE_FATAL_INVARIANT(storage != nullptr || count == 0);
    return start_storage_<T>(storage, count);
}

}  // namespace detail

// Starts the lifetime of count objects of type T over the storage, and gives
// the address of the first object.  The bytes can come from outside the
// program, so each bit pattern of T is a value (BitValid of
// foundation/core/Scalar.h): no bool, no closed enumeration and no pointer.
// The storage must hold count * sizeof(T)
// bytes aligned for T.  The element is const when the storage or T is const.
// The address is no View: a View of the objects comes from the form of
// start_as_array over a View of bytes (foundation/core/Region.h), or from the
// owner of the storage.  The asm statement of the start is
// detail::start_storage_ of foundation/core/Region.h, whose comment tells how
// a start works.
//
// An object starts only at an address that is aligned for its type, and the
// count and the storage must give a run that a View can hold.  So the function
// ends the process for a storage that is not aligned for T, for a count past
// max_view_count(sizeof(T)) and for a null storage with a count, in each build
// and under each contract semantic.  The three checks are
// CRUCIBLE_FATAL_INVARIANT, whose failure path does not return.  A contract
// check is not used, because its handler returns under the observe semantic.
// GCC then keeps each load after a start of an unknown alignment, and a test
// of the asm statement would see no start with no statement.  The address of a
// local of a known alignment folds the check of the alignment.  The checks
// read the storage before the asm statement, because the statement hides the
// pointer from the optimizer.
//
// Volatile storage is refused, because a View holds no volatile element.  A
// caller that reads through volatile converts the address of an element to a
// pointer to volatile, which is an implicit conversion.  An array type T is
// refused for the same reason: a caller starts the lifetime of its elements.
template <ImplicitLifetimeThroughout T, typename Storage>
    requires(!std::is_volatile_v<Storage> && ::foundation::core::ViewElement<element_for_storage_t<Storage, T>>
             && ::foundation::core::BitValid<T>)
[[nodiscard]] CRUCIBLE_INLINE element_for_storage_t<Storage, T>* start_as_array(Storage* storage,
                                                                                std::size_t count) noexcept {
    return detail::start_over_own_bytes_<T>(storage, count);
}

template <ImplicitLifetimeThroughout T, typename Storage>
    requires(!::foundation::core::BitValid<T>)
void start_as_array(Storage* storage, std::size_t count) = delete(CRUCIBLE_CHECKED_BITS_REFUSAL);

}  // namespace foundation::lifetime
