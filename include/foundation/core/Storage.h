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
//   StoragePlace<Place>            the gate of the token of a place (the place)
//   SameStorage<Facts, Other>      true when the two name one constant layout
//   PlaceRight<Place>              the proof of one take that its caller holds the
//                                  token of the place
//   take_storage_<Facts>(alloc)    the storage of a constant layout
//   take_storage_<Facts>(alloc, count)
//                                  the storage of count elements
//   give_storage_<Facts>(first)    gives the storage of a constant layout back
//   give_storage_<Facts>(first, count)
//                                  gives the storage of count elements back
//   clear_ended_<Facts>(first)     the clear of a block whose object ended, when
//                                  the element holds a secret
//
// Facts
//   An owner names its facts one time, in one alias, and its take and its give
//   both read that alias.  So the two always name one layout.  The owner names
//   no size class and no front of a heap.  Naming the facts of T completes no T,
//   so the owner of an object of a declared type can name them in its state.
//
//   The four templates above are the only facts.  ConstantStorage and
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
// Place
//   The place of the facts is the type of the allocation token.  A take asks for
//   the token, which the mint of the owner got from its caller, so no owner takes
//   storage with no capability.  A give asks for none: a destructor has no token,
//   and a release needs no authority.  It reads the type of the place alone.
//   Alloc of foundation/core/AllocTag.h is the one place: the heap of the calling
//   thread.  It is an empty type, so no owner holds a byte for its place.  A take
//   and a give name their place with a static assertion, so a place with no arm in
//   this header does not fall through to the heap.
//
//   An owner writes PlaceRight<typename Facts::place> in the signature of its
//   constructor and passes it to the take.  So an owner of another place writes the
//   same words, and no owner reads what the right carries.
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
// Next step
//   Three more takes fit beside the first, with the same facts and the same give:
//   take_zeroed_storage_<Facts> for an owner whose bytes read zero,
//   try_take_storage_<Facts> for an owner that takes a refusal as a value, and
//   try_take_zeroed_storage_<Facts> for both.  An owner with some runs of one
//   count in one block, such as a SlotMap, needs one more template of facts,
//   SharedRuns<Align, First, Rest...>.  Each one comes with the first owner that
//   needs it.
//
// The door is in namespace detail, as the raw door is: code outside the base gets
// storage only from an owner of the base.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Platform.h>
#include <foundation/alloc/HeapFront.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Zeroize.h>
#include <foundation/reflect/Annotation.h>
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
        return ::foundation::alloc::bytes_of_slots<T, Align>(elements);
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

// The facts of an owner whose count comes from the run time (the facts).
template <class Facts>
concept BoundedStorage = is_instance_of_<Facts, ^^BoundedCount>() && StoragePlace<typename Facts::place>;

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
// no owner stores one from a parameter, returns one or hands one on, and no mint
// takes one in place of the token (AllocationCapability).  The convention reads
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
    constexpr PlaceRight(PlaceRight const&) noexcept = default;

    [[no_unique_address]] handle_type handle_;
};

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

// The arms of the heap of the calling thread, the place Alloc.  They are no
// templates: the layout and the class of an owner are constants at the call, and
// the inliner folds them.  A template would cost the compiler some functions for
// each type of owner.
//
// The storage of a layout from the raw door.  It is not null: the raw door ends
// the process at a refusal.  The tree compiles with
// -fno-delete-null-pointer-checks, so GCC does not read returns_nonnull of that
// door.  The fact stands here, so an owner that ends in the function of its mint
// tests no null.
[[nodiscard, gnu::always_inline]] inline void* take_by_call_(::foundation::alloc::Layout layout) noexcept {
    void* const storage = heap_allocate_(layout);
    [[assume(storage != nullptr)]];
    return storage;
}

// The storage of a layout of the class: the pop of the bin of the calling thread,
// or the raw door when the bin is empty.  No block has the address 0.
[[nodiscard, gnu::always_inline]] inline void* take_by_pop_(::foundation::alloc::Layout layout,
                                                            ::foundation::alloc::SizeClass size_class) noexcept {
    using Door = ::foundation::alloc::detail::ConstantBlockDoor;
    ::foundation::alloc::HeapFront& front = ::foundation::alloc::current_front();
    if (!Door::holds_block(front, size_class)) [[unlikely]] {
        return take_by_call_(layout);
    }
    void* const storage = __builtin_bit_cast(void*, Door::pop(front, size_class));
    [[assume(storage != nullptr)]];
    return storage;
}

// The block of a layout of the class back to its heap: the push of an own block
// into a bin with room, or the raw door, which makes each check.
[[= ::foundation::core::free_door{}]] [[gnu::always_inline]] inline void
    give_by_push_(void* storage, ::foundation::alloc::Layout layout,
                  ::foundation::alloc::SizeClass size_class) noexcept {
    using Door = ::foundation::alloc::detail::ConstantBlockDoor;
    ::foundation::alloc::HeapFront& front = ::foundation::alloc::current_front();
    ::foundation::alloc::AddressWord const word =
        ::foundation::alloc::strip_tag(__builtin_bit_cast(::foundation::alloc::AddressWord, storage));
    if (!Door::takes(front, size_class, word)) [[unlikely]] {
        heap_release_(storage, layout);
        return;
    }
    Door::push(front, size_class, word);
}

// Gives the storage of the constant layout of the facts.  The bytes hold no value
// until the caller writes them, and the result is not null.  A second place gets
// an arm of its own here, which reads the handle of the right.  A place that can
// refuse has no arm here: its takes give an error of the place, through a door of
// its own (the next step).  Complexity: O(1), eleven instructions before a block
// of the bin.
template <ConstantStorage Facts>
[[nodiscard, gnu::always_inline]] inline void*
take_storage_(PlaceRight<typename Facts::place> const& /*right*/) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this take");
    if constexpr (inline_class_<Facts>.is_some()) {
        return take_by_pop_(Facts::layout, found_inline_class_<Facts>());
    } else {
        return take_by_call_(Facts::layout);
    }
}

// Gives the storage of count elements, with the same promises.
template <BoundedStorage Facts>
[[nodiscard, gnu::always_inline]] inline void* take_storage_(PlaceRight<typename Facts::place> const& /*right*/,
                                                             typename Facts::count count) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this take");
    return take_by_call_(Facts::layout_of(count));
}

// Clears each byte of the storage of an ended object whose type holds a secret
// (HoldsSecret of foundation/core/Zeroize.h), and compiles to nothing for each
// other type.  An owner that ends its object and keeps the storage calls it, so no
// byte of a secret stays in storage with no object.
template <ConstantStorage Facts>
CRUCIBLE_INLINE void clear_ended_(typename Facts::element* first) noexcept {
    if constexpr (Facts::holds_secret) {
        zeroize_storage_(static_cast<void*>(first), Facts::layout.bytes().raw());
    }
}

// Gives back the storage that take_storage_ gave for the same facts.  Each object
// in it ended before the call, and first is not null.  Complexity: O(1), one load
// of the map and three compares before the push, and one memset for an element
// that holds a secret.
template <ConstantStorage Facts>
CRUCIBLE_INLINE void give_storage_(typename Facts::element* first) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this give");
    clear_ended_<Facts>(first);
    if constexpr (inline_class_<Facts>.is_some()) {
        give_by_push_(static_cast<void*>(first), Facts::layout, found_inline_class_<Facts>());
    } else {
        heap_release_(static_cast<void*>(first), Facts::layout);
    }
}

// Gives back the storage of count elements.  The state of an owner keeps the raw
// word of the count of its take, because it is trivially copyable, so the count
// comes as that word.  The clear of a secret covers the bytes of the layout.
template <BoundedStorage Facts>
CRUCIBLE_INLINE void give_storage_(typename Facts::element* first, ElementCount count) noexcept {
    static_assert(AllocationCapability<typename Facts::place>, "the place of the facts has no arm in this give");
    ByteCount const bytes = Facts::bytes_of(count);
    if constexpr (Facts::holds_secret) {
        zeroize_storage_(static_cast<void*>(first), bytes.raw());
    }
    heap_release_storage_(static_cast<void*>(first), bytes);
}

}  // namespace foundation::core::detail
