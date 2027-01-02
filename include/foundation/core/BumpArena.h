#pragma once

// The arenas of the Ref family: bump allocators over a list of blocks, each
// with a brand that names the arena.
//
//   mint_bump_arena<Tag>(block_size)   a BumpArena<Tag> of a named arena tag
//   with_bump_arena(alloc, block_size, body)
//                                      calls body with a BumpArena of the
//                                      scope brand of the call, and ends the
//                                      arena after the body
//   mint_box<BumpArena<Tag>>(alloc, block_size)
//                                      a Box of a BumpArena of a named tag
//   arena.make<T>(alloc, args...)      one T in the arena, as a Ref<T, Brand>
//   arena.array(alloc, count, fill)    count copies of fill in the arena, as an
//                                      ArenaRun<T, Brand>.  A count of zero
//                                      gives the empty run and takes no bytes
//   arena.build_array<T>(alloc, count, make)
//                                      count elements in the arena, each the
//                                      value that make(RunStart) gives for its
//                                      position, built in its place with no
//                                      copy, as an ArenaRun<T, Brand>
//   arena.write_array<T>(alloc, count, writer)
//                                      count elements in the arena with no
//                                      fill, that writer copies through an
//                                      ArenaWriteLease<T>, each one time, as
//                                      an ArenaRun<T, Brand>
//   arena.try_take_block(alloc)        takes the first block before the first
//                                      object, or gives the AllocError of its
//                                      storage
//   arena.try_take_block(alloc, block, filled_now)
//                                      the same for a thread that fills the
//                                      first filled_now bytes now and that can
//                                      wait
//   retained_bytes()                   the bytes of each block of the arena
//   arena.position_of(object)          the ArenaPosition of an object that the
//                                      arena made, or no value for an object
//                                      of another arena
//   arena.at(position)                 the object of a position of this arena,
//                                      as a Ref of the brand, or no value for
//                                      a position of another arena
//   ArenaBlockSize                     the block_size of each door: a constant
//                                      Quantity above zero, or such a size
//                                      plus(more) bytes.  A constant of zero
//                                      bytes does not compile
//
// An allocation is a bump of an offset in the current block and a mask of
// the address for the alignment.  The allocation capability is the first
// argument, so each allocation shows at its call site.  When the block is
// full, the cold path moves to the next block that holds the request.  Block
// k holds at least block_size << k bytes (saturating), so 64 blocks hold more
// bytes than an address space has, and the list is a fixed array with no
// heap of its own.  Each block comes from the allocation door of
// foundation/core/Heap.h.  The state and the cold bodies are in one core that
// is no template, detail::BumpArenaCore, so each brand shares one copy of
// the cold code.
//
// The arena ends no object, so make, array and build_array take only a type
// with a trivial destructor that holds no linear value.  A linear value in the
// arena would end with no consume.  A Ref or an ArenaRun of an arena owns
// nothing, and its bytes die when the arena ends, or when the epoch that gave
// them ends.
//
// One part of an object has an end: a KeptSlot of foundation/core/ArenaShare.h, which
// owns a share of a different arena.  make puts each such slot of the new object on a
// list of the arena, in 24 bytes of the arena, and the end of the arena releases the
// share of each filled slot.  A class with a slot takes the build key of a named tag, so
// only make of such an arena builds it, and no array and no epoch holds one.
//
// The Ref<T, Brand> of make copies, and so does the View<T> of a run.  Each
// copy of a target that is not const can write the object.  So an object of an
// arena can have more than one name that writes it, on one thread and outside
// a frame.
//
// Objects of an arena
//   An object of an arena lives until the arena or its epoch ends, and a
//   caller reaches it again through a Ref, a run, a link or a position.  The
//   type of the arena names no object of it, so the store check of a frame
//   body (foundation/core/CaptureStore.h) reads no object of an arena that the
//   body captures.  So an object of an arena holds no borrow of a different
//   owner that can end first, and make, array and build_array refuse a type that
//   can hold one (ArenaKeeps).  The walk reads each base, each member and each
//   element by value, at each depth:
//     - A Ref, a Link, an ArenaRun and a run of an ArenaRunSet pass when the
//       life of their owner outlives the life of the arena (Outlives of
//       foundation/core/Life.h): a loan of static storage, and, in the arena of a
//       scope, a loan of an outer call that the body of the scope names in a
//       capture.  They do not pass with a named tag, also not with the tag of the
//       arena itself, because two arenas can have one tag, and the other one can
//       end first.  The walk reads the brand of a borrow as owner_brand of
//       foundation/core/TypeParts.h
//     - A KeptSlot of foundation/core/ArenaShare.h passes, because it owns a share
//       of the arena of its object
//     - A slot of a frame passes when it names the tag of the arena, such as a
//       FrameLink of foundation/core/ArenaFrame.h.  Only a store of a frame
//       fills it, with a holder and a target in one arena
//     - An epoch and the arena of a scope have no tag of their own, and the
//       brand of each names one run.  So an object of an epoch keeps the borrows
//       of that epoch, and an object of a scope the borrows of that scope
//     - Each other class that states refers{}, refers_unique{} or
//       refers_deep{} is a refusal, such as a View, a Ref of the erased brand
//       and a class outside the base that states the mark.  So is a class of the
//       base that takes the brand of a call as its own argument, such as a
//       BrandedIndex, which proves a fact of a frame
//     - A class that names a call only through an argument, such as an Option, a
//       Record or a FixedList of a loan, and a class template of a caller, such as a
//       Node<Brand>, pass when each call that they name outlives the arena and each
//       of their parts passes
//     - A named class with a loan of a call as a member, also a local class, stops
//       the build where a walk reads it (refuse_scope_member_ of
//       foundation/core/TypeParts.h).  So write such a node as a class template of
//       the brand
//     - A reference member, a pointer to an object and an incomplete class are
//       refusals.  A class whose state reflection does not show stops the
//       build, because the walk cannot tell what it holds
//     - A void* passes only as the first type argument of a class of the base
//       that states stated_address{}, such as a Tagged<void*, Tag>
//       (is_stated_address_ of foundation/core/TypeParts.h).  That class
//       states an address that no reader follows, and each raw pointer
//       outside the base is a finding of the quarantine.  Each other void*
//       can be a borrow with no type, as in a CallRef or an Option<void*>.
//       So a StaticText and a RunAddress are refusals too, although neither
//       one dangles
//     - A class that holds its values in raw storage, such as an Option, and an
//       owner of the base, such as an Atomic, give their type arguments
//     - A class template with raw bytes that could hold a value of a type
//       argument, and with no member of that type, stops the build
//       (holds_raw_words of foundation/core/TypeParts.h).  One limit stays:
//       bytes have no type, so an array of bytes passes, and the walk does not
//       see a borrow that code writes into it as bytes
//   The walk trusts the brand of a Ref.  A type that states an arena tag as its
//   brand_type gives a Ref of that tag for each of its objects (to() of
//   foundation/core/Ref.h), so only an arena of the tag builds such an object: each
//   constructor takes the build key that make gives (ArenaBuildKey).  The walk trusts
//   no statement about the order of two arenas, because no mark tells how long a life
//   is (foundation/core/Life.h).
//
// Brands of an arena
//   The brand of an arena is its first template argument, and each Ref and
//   each ArenaRun of the arena carries it.  The brand is one of three kinds:
//     - A member tag (foundation::brand::arena_member_brand).  A class nests
//       the tag beside its one member of the arena.  The rule brand-escape of
//       the quarantine plugin refuses a tag that does not name exactly one
//       member, and a local or a static object of an arena of the tag.
//     - A family tag (foundation::brand::arena_family_brand), such as the
//       arenas of the regions of the DAG.  No rule counts its arenas, so two
//       arenas of one family share the brand: a Ref of one fits a variable or a
//       parameter that names the other.  An object of an arena keeps no such
//       Ref (objects of an arena), so no link goes from one arena to the other.
//     - The life of a call of with_bump_arena (CallLife of foundation/Brand.h).
//       It names the scope brand of the call site and the body, so the captures of
//       the body show which other calls are open around the arena.  The arena
//       lives in the frame of the door, the result of the body holds no borrow
//       but a loan of an outer call and names no brand of the scope, and the
//       body stores no borrow outside the scope.
//   make, array and build_array take the arena by a parameter that
//   CRUCIBLE_LIFETIMEBOUND marks.  So the rule view-escape refuses a return of a Ref or a run of a
//   local arena.  erase_brand of foundation/core/Ref.h refuses the scope
//   brand and each brand of an arena: a member tag, a family tag and an
//   epoch brand.  So a Ref of an arena keeps the brand of its arena.  Two
//   objects of one owner class share a member tag, which no type tells
//   apart.
//
// Epochs
//   The epoch arenas of foundation/alloc/EpochArena.h hold a reservation of
//   their own, and give its bytes only in epochs.  Their one door to the
//   private doors of this header (the lend of a Ref, the build key, the run
//   and the lease of write_array) is EpochCoreDoor of that header.
//
//   With AddressSanitizer, a new block poisons each of its bytes, and each
//   allocation unpoisons only the bytes that it gives (foundation/os/Poison.h).
//   A read past the bytes of an allocation then ends the process with a
//   report.
//
// The cold path and the end of the arena are in
// src/foundation/os/BumpArena.cpp, which calls the allocation door and the
// poison door.  The poison door is in a layer above this header, so this
// header declares the one call that the bump needs.

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Transfer.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/ArenaShare.h>
#include <foundation/core/ArenaTag.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Identity.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Link.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/Side.h>
#include <foundation/core/Storage.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/Zeroize.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <new>
#include <type_traits>

namespace foundation::alloc {

// The door of the epoch arenas to the private doors of this header: the lend
// of a Ref, the build key, the run and the lease of write_array.  The class
// has no definition here.  Its one definition is in
// foundation/alloc/EpochArena.h, which the home row of utils/rule-table.txt
// names.
class EpochCoreDoor;

}  // namespace foundation::alloc

namespace foundation::core {

// A type whose objects can live in an arena.  An arena ends no object and clears no
// byte of one, so the end of T runs no code, and T holds no secret (HoldsSecret of
// foundation/core/Zeroize.h): the bytes of a secret would go back to the heap in a
// free block.  T is not const, because the arena writes it.  Each gate of a
// BumpArena and of an EpochArena names this concept.
template <class T>
concept ArenaHolds = !std::is_const_v<T> && std::is_trivially_destructible_v<T> && !HoldsSecret<T>;

// The arguments of make<T>: a type that the arena can hold and that the
// arguments build with no throw, and the allocation capability.  The arena
// ends no object, so T holds no linear value (HoldsNoLinearValue of
// foundation/Linear.h): a linear value in the arena would end with no
// consume.
template <class T, class Marker, class... Args>
concept CanMakeInArena = RefTarget<T> && ArenaHolds<T> && ::foundation::linear::HoldsNoLinearValue<T>
                      && std::is_nothrow_constructible_v<T, Args&&...> && AllocationCapability<Marker>;

namespace detail {

// The blocks of an arena (the definition below).  ArenaRefDoor names it as a
// friend, so this declaration stands before the door.
class BumpArenaCore;

// The source of a build key in an unevaluated test of a constructor.  A key has no
// move, so only a prvalue gives the parameter of a constructor, and the conversion
// gives one.  No code makes a source, so no code gets a key from it.
template <class Tag, class T>
class BuildKeySource final : ::foundation::NoObject<BuildKeySource<Tag, T>> {
public:
    [[noreturn]] operator ArenaBuildKey<Tag, T>() const noexcept {
        fatal("no code makes the source of a build key, so no code converts one");
    }
};

}  // namespace detail

// A T whose constructor takes the build key of the tag and then the arguments,
// with no throw, and that only an arena of the tag builds (ArenaBuildKey of
// foundation/core/Ref.h).  The test of the constructor comes first, so only a
// class that takes a key gets the read of its constructors.
template <class T, class Tag, class... Args>
concept TakesArenaKey = std::is_nothrow_constructible_v<T, detail::BuildKeySource<Tag, T> const&, Args&&...>
                     && detail::is_built_only_by_arena_v<T, Tag>;

// The arguments of make<T> in an arena of the tag: the arguments of
// CanMakeInArena, or the same for a T that takes the build key of the tag before
// the arguments.
template <class T, class Tag, class Marker, class... Args>
concept ArenaMakes = CanMakeInArena<T, Marker, Args...>
                  || (RefTarget<T> && ArenaHolds<T> && ::foundation::linear::HoldsNoLinearValue<T>
                      && TakesArenaKey<T, Tag, Args...> && AllocationCapability<Marker>);

// The arguments of make<T> of a T that holds a linear value: the deleted twin
// of make binds to them.
template <class T, class Marker, class... Args>
concept MakesLinearInArena = RefTarget<T> && ArenaHolds<T> && (!::foundation::linear::HoldsNoLinearValue<T>)
                          && std::is_nothrow_constructible_v<T, Args&&...> && AllocationCapability<Marker>;

// The arguments of array: an element that the arena can hold, that copies
// with no throw and that holds no linear value, for the reason of
// CanMakeInArena, and the allocation capability.
template <class T, class Marker>
concept CanFillArenaArray = ViewElement<T> && ArenaHolds<T> && ::foundation::linear::HoldsNoLinearValue<T>
                         && std::is_nothrow_copy_constructible_v<T> && AllocationCapability<Marker>;

// The brand of a BumpArena: a named arena tag, or the scope brand of
// with_bump_arena.
template <class Brand>
concept ArenaBrand = NamedArenaTag<Brand>
                  || (::foundation::brand::IsFreshBrand<Brand> && detail::is_scope_brand_(std::meta::dealias(^^Brand)));

template <ArenaBrand Brand>
class BumpArena;

// The class of an arena of the brand that builds objects through the doors
// of ArenaBuilds: the BumpArena of an arena brand.  An Epoch of
// foundation/alloc/EpochArena.h has doors of its own.
template <class Arena, class Brand>
concept ArenaOfBrand = std::same_as<Arena, BumpArena<Brand>>;

// The doors make, array, build_array and write_array of a BumpArena (the
// definition below).
template <class Arena, class Brand>
    requires ArenaOfBrand<Arena, Brand>
class ArenaBuilds;

namespace side {

// The role of the offset of a window from the first element of its run.
struct RunStart final {};

}  // namespace side

// The offset of a window of an ArenaRun from the first element of the run, in
// elements.  The count of the window is an ElementCount, so the two arguments
// of window have two types.
using RunStart = Side<side::RunStart, ElementCount>;

// The arguments of build_array: an element that the arena can hold and that
// holds no linear value, because the arena ends no object, and a callable
// that gives the element of each position as a value of the element type,
// with no throw.  The value builds the element in its place, so the element
// needs no copy and no move.  The door calls make one time for each element,
// and a call is no consume, so the door also asks that make holds no linear
// value (the deleted twin of build_array).
template <class T, class Marker, class Make>
concept CanBuildArenaArray =
    ViewElement<T> && ArenaHolds<T> && ::foundation::linear::HoldsNoLinearValue<T>
    && ::foundation::linear::LentNothrowCall<Make&, RunStart>
    && std::same_as<::foundation::linear::lent_result_t<Make&, RunStart>, T> && AllocationCapability<Marker>;

// The door of a BumpArena and an Epoch to the door of a Ref (the doors of the
// owners above foundation/core/Ref.h), and to the build key of each object.  Its
// members are private, and BumpArena, the core and the door of the epochs
// (EpochCoreDoor of foundation/alloc/EpochArena.h) are its friends.  The
// invariant: make() lends the object that the arguments built in new bytes of the
// arena, with the brand of the arena or of the epoch, and it builds one key for
// the one object that it builds.  An Epoch lends the core of its arena to itself
// with the epoch brand, and only with_epoch builds an Epoch, in its own frame.  A
// home owner row of utils/rule-table.txt keeps this definition in this header.
class ArenaRefDoor final : ::foundation::NoObject<ArenaRefDoor> {
    template <ArenaBrand Brand>
    friend class BumpArena;
    friend class ::foundation::alloc::EpochCoreDoor;
    friend class detail::BumpArenaCore;

    // The build key of one T in an arena of the tag.
    template <class Tag, class T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr ArenaBuildKey<Tag, T> build_key_() noexcept {
        return ArenaBuildKey<Tag, T>{};
    }

    // An object of the bytes of the arena, as a Ref of the brand.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

// A run of elements that an arena of the brand built: a View with the brand
// of its arena.  Only the arena builds a run that is not empty, through
// ArenaArrayDoor below.  A run converts to a run of const elements, and
// window gives a part of a run, each with the same brand.  So a field that
// holds a run of the brand takes only bytes of an arena of the brand.  view()
// gives the View of an lvalue run for a read in place.  That View carries no
// brand (the epochs of foundation/alloc/EpochArena.h).
//
// A const run gives its elements only as const, as a Link does.  A run of
// elements that are not const copies only from a run that is not const.  A
// run of const elements copies also from a const run, because the copy gives
// only const elements too.  ConstCopyGate of foundation/core/Link.h gives the
// two forms.  So a reader of a const object that holds a run writes no
// element through the run, and the run states refers_deep{^^T}
// (foundation/Transfer.h), which names T as its target.  The check file of
// this header pins each const door and each copy.
template <ViewElement T, ::foundation::brand::IsBrand Brand>
class[[= ::foundation::transfer::refers_deep{^^T}]][[= detail::names_owner_second{}]] ArenaRun final {
public:
    using brand_type = Brand;

    // The empty run, which names no byte.
    constexpr ArenaRun() noexcept = default;

    // The run declares no copy and no move.  Its gate gives the copy: from a
    // run that is not const, or also from a const run of const elements.  A
    // class that holds a run, such as a FrameRun, gets the same copy.

    // The run of the same elements as const, with the same brand, also from
    // a const run.
    template <class Writable>
        requires std::same_as<Writable const, T> && (!std::same_as<Writable, T>)
    constexpr ArenaRun(ArenaRun<Writable, Brand> const& other) noexcept : run_{other.run_} {}

    // The elements of the run, as const from a const run.  A run of a
    // temporary has no View, because the View would outlive the name of the
    // run.
    [[nodiscard]] constexpr View<T> view() & noexcept { return run_; }
    [[nodiscard]] constexpr View<T const> view() const& noexcept { return run_; }
    void view() const&& = delete("a View of a temporary run outlives the name of the run: name the run first");

    // The count elements from start, as a run of the same brand, or no run
    // when they do not fit in this run.  A const run gives a run of const
    // elements.  The result is an Option<ArenaRun>, which the class cannot
    // name before it is complete.
    [[nodiscard]] constexpr auto window(RunStart start, ElementCount count) & noexcept {
        Option<View<T>> const part = run_.window(start.value().raw(), count.raw());
        return part.match([](View<T> const& found) noexcept { return Option<ArenaRun>::some(ArenaRun{found}); },
                          []() noexcept { return Option<ArenaRun>{}; });
    }
    [[nodiscard]] constexpr auto window(RunStart start, ElementCount count) const& noexcept {
        using ConstRun = ArenaRun<T const, Brand>;
        Option<View<T>> const part = run_.window(start.value().raw(), count.raw());
        return part.match(
            [](View<T> const& found) noexcept { return Option<ConstRun>::some(ConstRun{View<T const>{found}}); },
            []() noexcept { return Option<ConstRun>{}; });
    }

    // The count of the elements.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return run_.size(); }

private:
    friend class ArenaArrayDoor;
    template <ViewElement, ::foundation::brand::IsBrand>
    friend class ArenaRun;

    constexpr explicit ArenaRun(View<T> run) noexcept : run_{run} {}

    View<T> run_{};
    [[no_unique_address]] ConstCopyGate<T> gate_{};
};

// An object type that an arena of the brand can keep (objects of an arena): each borrow
// in it outlives the arena (holds_loose_borrow_ of foundation/core/Choice.h).
template <class T, class Brand>
concept ArenaKeeps = !detail::holds_loose_borrow_(^^T, ^^Brand);

// The reason of each deleted door of an arena for a type that it cannot keep.
#define CRUCIBLE_ARENA_KEEPS_REFUSAL                                                                               \
    "an object of an arena lives until the arena ends, so it holds no borrow of a different owner that can end "   \
    "first, and two arenas can have one named tag: link through a slot of a frame, which fills the holder and "    \
    "the target from one arena (FrameLink of foundation/core/ArenaFrame.h).  An object of a scope or of an epoch " \
    "holds a Ref, a Link or an ArenaRun of that scope or epoch.  An object of a scope also holds one of an outer " \
    "call that the body of the scope names in a capture, and an object of each arena holds one of static "         \
    "storage.  Hold a copy of the value, and not a View, a Ref of the erased brand or a pointer.  An object that " \
    "needs one of a different arena owns a share of that arena (KeptSlot of foundation/core/ArenaShare.h).  An "   \
    "Option, a Record, a list and a class template of the brand hold a loan by the same rule as the loan alone"

namespace detail {

// Marks the count bytes from first as addressable, for the bump.  Only a
// build with AddressSanitizer has a body, in src/foundation/os/BumpArena.cpp.
// In each other build the call costs nothing.
#if defined(__SANITIZE_ADDRESS__)
void bump_unpoison_(void const* first, std::size_t count) noexcept;
#else
inline void bump_unpoison_(void const* /*first*/, std::size_t /*count*/) noexcept {}
#endif

// Ends the process for an array of count elements of element_bytes bytes
// past the largest count of a View.  The report is out of line, so the frame
// of array() holds no arguments of a report and no stack canary.
[[noreturn, gnu::cold, gnu::noinline]] void refuse_arena_array_(std::size_t count, std::size_t element_bytes) noexcept;

// Ends the process for a next address of an arena that does not fit in the
// address space at the alignment.  The report is out of line, as the report
// of refuse_arena_array_ is, so the frame of the bump holds no stack canary.
[[noreturn, gnu::cold, gnu::noinline]] void refuse_arena_address_(std::size_t alignment) noexcept;

// The address at the alignment, or the end of the process when the rounding
// does not fit in the address space.  An alignment of a type is at most the
// size of half the address space.  On x86_64, bit 63 of a user address is
// zero, also with linear address masking, so the optimizer reads that the
// rounding does not wrap, and the test of the Option folds away.  On aarch64
// the top byte of an address can hold a tag (TBI, MTE, HWASan), so an
// address can be above __PTRDIFF_MAX__, and that arm makes no assumption
// about the address.  The refusal is out of line.
[[nodiscard, gnu::always_inline]] inline std::uintptr_t arena_aligned_(std::uintptr_t address,
                                                                       std::size_t alignment) noexcept {
#if defined(__x86_64__)
    [[assume(address <= static_cast<std::uintptr_t>(__PTRDIFF_MAX__))]];
#endif
    [[assume(alignment <= static_cast<std::size_t>(__PTRDIFF_MAX__))]];
    Option<std::uintptr_t> rounded = align_up(address, std::uintptr_t{alignment});
    if (rounded.is_none()) [[unlikely]] {
        refuse_arena_address_(alignment);
    }
    return std::move(rounded).value_or(0);
}

// ArenaBlockSize calls this function for a size of zero bytes.  It has no
// definition, so the call is no constant expression, and the error of the
// compiler names the rule.
void arena_block_size_must_be_above_zero() noexcept;

}  // namespace detail

// The size of each block of an arena: a count of bytes above zero.  A
// constant Quantity converts at compile time, and a constant of zero bytes
// does not compile.  plus(more) gives a larger size, which stays above zero,
// so a size that a caller adds up at run time takes no check.
class ArenaBlockSize final {
public:
    // The size of a constant Quantity.  The constructor is implicit, so a
    // door of an arena takes a constant Quantity as it is.
    consteval ArenaBlockSize(Quantity<unit::Byte, std::size_t> bytes) noexcept : bytes_{bytes.raw()} {
        if (bytes_ == 0) detail::arena_block_size_must_be_above_zero();
    }

    // This size plus more bytes.  The sum saturates at the largest size_t,
    // so it stays above zero.  The sum is a copy of this size with the new
    // count, so no constructor takes a count of run time.
    [[nodiscard]] constexpr ArenaBlockSize plus(Quantity<unit::Byte, std::size_t> more) const noexcept {
        ArenaBlockSize sum = *this;
        sum.bytes_ = saturating_add(bytes(), more).raw();
        return sum;
    }

    // The count of bytes, above zero.
    [[nodiscard]] constexpr Quantity<unit::Byte, std::size_t> bytes() const noexcept {
        return Quantity<unit::Byte, std::size_t>{bytes_};
    }

private:
    std::size_t bytes_ = 1;
};

// The door of an arena to the raw constructors of a View (the doors of the
// owners above this header in foundation/core/Region.h) and to the
// constructor of an ArenaRun.  The invariant: the bump of the arena gave
// count * sizeof(T) bytes at the alignment of T, and its loop built each
// element.  So the run of the count elements holds live elements only.  The
// core of the arena and the door of the epochs (EpochCoreDoor of
// foundation/alloc/EpochArena.h) are the friends, and a home owner row of
// utils/rule-table.txt keeps this definition in this header.
class ArenaArrayDoor final : ::foundation::NoObject<ArenaArrayDoor> {
    friend class detail::BumpArenaCore;
    friend class ::foundation::alloc::EpochCoreDoor;

    // The count elements that the arena built from first, as a run of the
    // brand of the arena.
    template <class T, class Brand>
    [[nodiscard]] static ArenaRun<T, Brand> built_run_(T* first, std::size_t count) noexcept {
        return ArenaRun<T, Brand>{View<T>{first, count}};
    }
};

// The write-only lease of the new elements of write_array of an arena.  The
// writer writes the elements in order, from the first, and each element one
// time.  Each write builds its element with the copy constructor of T from a
// T, so no element starts over the bytes of another type.  That holds for a T
// whose lifetime only a constructor starts, such as a T that states
// no_start_over_bytes.  The lease has no read: no view(), no get() and no
// reference to an element.
//
//   put(value)      copies value into the next element
//   put_run(run)    copies the elements of a View of T into the next elements
//   remaining()     the count of elements with no write
//
// A write past the last element writes nothing and counts its elements.  When
// the writer returns, the door ends the process if an element has no write
// or a write went past the last element.  That check is one compare of the
// two counts at the end of the lease, and no mark for each element.  The
// lease does not copy and does not move, so it stays in the frame of the door.
template <class T>
    requires ViewElement<T> && ArenaHolds<T> && std::is_nothrow_copy_constructible_v<T>
class [[nodiscard]] ArenaWriteLease final {
    T* next_ = nullptr;
    std::size_t remaining_ = 0;
    std::size_t refused_ = 0;
    // The seal makes the class no image of bytes, so no byte route builds one.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    friend class detail::BumpArenaCore;
    friend class ::foundation::alloc::EpochCoreDoor;

    // The count new elements from first.  Only the core of an arena and the
    // door of the epochs make a lease, over the bytes that a bump gave.
    constexpr ArenaWriteLease(T* first, std::size_t count) noexcept : next_{first}, remaining_{count} {}

    // The one compare at the end of the lease: no element with no write, and
    // no write past the last element.
    [[nodiscard]] constexpr bool is_fully_written_() const noexcept { return (remaining_ | refused_) == 0; }

public:
    ArenaWriteLease(ArenaWriteLease const&) = delete("a lease writes the elements of one run, and a copy would write "
                                                     "them two times");
    ArenaWriteLease& operator=(ArenaWriteLease const&) = delete("a lease writes the elements of one run");

    [[nodiscard]] constexpr std::size_t remaining() const noexcept { return remaining_; }

    // Copies value into the next element.  Complexity: O(1).
    CRUCIBLE_INLINE void put(T const& value) & noexcept {
        if (remaining_ == 0) [[unlikely]] {
            ++refused_;
            return;
        }
        ::new(static_cast<void*>(next_)) T(value);
        ++next_;
        --remaining_;
    }

    // Copies each element of run into the next elements, in order.  Each
    // element starts in the copy constructor of T.  A run longer than
    // remaining() writes nothing.  Complexity: O(run.size()).
    CRUCIBLE_INLINE void put_run(View<T const> run) & noexcept {
        std::size_t const count = run.size();
        if (count > remaining_) [[unlikely]] {
            refused_ += count;
            return;
        }
        for (T const& value : run) {
            ::new(static_cast<void*>(next_)) T(value);
            ++next_;
        }
        remaining_ -= count;
    }

    // A value or a run of another type binds to these overloads, also a type
    // that converts to T, so the lease writes only elements of T.
    template <class U>
        requires(!std::same_as<std::remove_cvref_t<U>, T>)
    void put(U&& value) & = delete("a lease of T takes only a T: each element starts in the copy constructor of T, "
                                   "and never over the bytes of another type");
    template <class U>
        requires(!std::same_as<std::remove_cv_t<U>, T>)
    void put_run(View<U const> run) & = delete("a lease of T takes only a run of T: each element starts in the copy "
                                               "constructor of T, and never over the bytes of another type");
};

namespace detail {

// The fatal exit of a writer of write_array that left elements with no write,
// or that gave elements past the last one.
[[noreturn]] CRUCIBLE_COLD inline void refuse_written_arena_run_(std::size_t count, std::size_t unwritten,
                                                                 std::size_t refused) noexcept {
    fatal("the writer of write_array left {} of {} elements with no write, and gave {} elements past the last one",
          unwritten, count, refused);
}

namespace still_owner {

// The blocks of a BumpArena in the order of their allocation, the bytes of each, and the
// index of the current one.  An arena does not move, so its state is in the home of the
// owners that stay in their place.
struct BumpArenaState final {
    // The count of blocks that one arena can hold.
    static constexpr std::uint32_t max_blocks = 64;

    // The alignment of each block.  A larger alignment of an element costs
    // slack bytes in the block, because the bump aligns the address.
    static constexpr std::size_t block_alignment = 16;

    // The storage of one block: the take of a new block and the give at the end of an
    // arena read these facts (the facts of foundation/core/Storage.h).  A block holds
    // bytes of objects of many types, and no gate of an arena admits a secret
    // (ArenaHolds).
    using facts = BoundedCount<std::byte, block_alignment>;

    std::uint32_t current = 0;
    std::uint32_t count = 0;
    std::byte* blocks[max_blocks]{};
    std::size_t bytes[max_blocks]{};

    // Each block of the arena (the blocks of an owner of foundation/core/Storage.h).
    // Complexity: O(count).
    template <class Visit>
    CRUCIBLE_INLINE static constexpr void for_each_block(BumpArenaState const& state, Visit const& visit) noexcept {
        for (std::uint32_t index = 0; index != state.count; ++index) {
            ::foundation::linear::call_lent(visit,
                                            HeldBlock<facts>{state.blocks[index], ElementCount{state.bytes[index]}});
        }
    }
};

}  // namespace still_owner

// One slot of an object of an arena that owns a share, and the slot before it.
struct KeptEntry final {
    Atomic<KeptAddress> const* word = nullptr;
    ReleaseOfBase* release = nullptr;
    KeptEntry* next = nullptr;
};

// The state of an arena of each brand and its cold bodies.  Only BumpArena
// and the doors of ArenaBuilds reach it.  The arena owns its blocks, and no
// door stores a pointer or a borrow that a caller gives.
class BumpArenaCore final {
public:
    static constexpr std::uint32_t max_blocks = still_owner::BumpArenaState::max_blocks;
    static constexpr std::size_t block_alignment = still_owner::BumpArenaState::block_alignment;

    BumpArenaCore(BumpArenaCore const&) = delete("an arena owns its blocks alone: a copy would free them two times");
    BumpArenaCore&
    operator=(BumpArenaCore const&) = delete("an arena owns its blocks alone: a copy would free them two times");
    BumpArenaCore(BumpArenaCore&&) = delete("a Ref of an arena names its blocks: build a new arena instead");
    BumpArenaCore& operator=(BumpArenaCore&&) = delete("a Ref of an arena names its blocks: build a new arena instead");

    // An arena with no block.  The type of the size holds it above zero.  The
    // constructor is open, because a core gives nothing by itself: each door
    // that gives bytes is private, and the arenas are its friends.
    explicit BumpArenaCore(ArenaBlockSize block_size) noexcept : block_size_{block_size.bytes().raw()} {}

    // Gives each block back to the allocation door.
    ~BumpArenaCore();

private:
    template <ArenaBrand Brand>
    friend class ::foundation::core::BumpArena;
    template <class Arena, class Brand>
        requires ArenaOfBrand<Arena, Brand>
    friend class ::foundation::core::ArenaBuilds;
    template <class Tag>
        requires NamedArenaTag<Tag>
    friend class ::foundation::core::SharedArena;

    // One T that the arguments build in new bytes, at the alignment of T, as a
    // Ref of the brand.  The brand is the tag of the build key too.  A T that
    // the arguments build alone gets the arguments alone.  Each other T of make
    // takes the build key of the tag (ArenaMakes), so it gets the key before the
    // arguments, and the key is the parameter itself (ArenaBuildKey of
    // foundation/core/Ref.h).  A T that takes the key has no constructor that the
    // arguments of make call alone, because no argument gives a key.  So the test
    // reads no constructor of a T that takes no key.
    template <class Brand, class T, class... Args>
    [[nodiscard, gnu::always_inline]] Ref<T, Brand> make_(PlaceRight<Alloc> const& right, Args&&... args) noexcept {
        void* const storage = bump_(right, sizeof(T), alignof(T));
        if constexpr (std::is_nothrow_constructible_v<T, Args&&...>) {
            return keep_slots_<Brand>(right, *::new(storage) T(static_cast<Args&&>(args)...));
        } else {
            return keep_slots_<Brand>(right, *::new(storage)
                                                 T(ArenaRefDoor::build_key_<Brand, T>(), static_cast<Args&&>(args)...));
        }
    }

    // Puts each KeptSlot of the object on the list of the arena, and gives the object as a
    // Ref of the brand.  An object with no slot costs nothing.  Complexity: the slots of T.
    template <class Brand, class T>
    [[nodiscard, gnu::always_inline]] Ref<T, Brand> keep_slots_(PlaceRight<Alloc> const& right, T& object) noexcept {
        if constexpr (HoldsKeptSlot<T>) {
            add_kept_entries_(hand_on_(right), ElementCount{kept_slot_count_v<T>});
            KeptEntry* entry = kept_;
            auto const keep = [&entry]<class Object, class Tag>(KeptSlot<Object, Tag> const& slot) noexcept {
                entry->word = &slot.word_;
                entry->release = &release_base_<Object>;
                entry = entry->next;
            };
            visit_kept_slots_(object, keep);
        }
        return ArenaRefDoor::lend_<Brand>(object);
    }

    // Puts count entries on the list, and the caller gives a slot to each one.  An object with a
    // slot is rare, so each make calls one body.  Complexity: linear in the count.
    void add_kept_entries_(PlaceRight<Alloc> right, ElementCount count) noexcept;

    // Releases the share of each filled slot of the list.  Complexity: linear in the slots.
    CRUCIBLE_COLD static void release_kept_(KeptEntry const* entry) noexcept;

    // count copies of fill in new bytes, at the alignment of T, as a run of
    // the brand.  A count of zero gives the empty run and takes no bytes.  A
    // count past the largest count of a View ends the process
    // (run_storage_).  Complexity: O(count).
    template <class T, class Brand>
    [[nodiscard]] ArenaRun<T, Brand> fill_(PlaceRight<Alloc> right, std::size_t count, T const& fill) noexcept {
        if (count == 0) {
            return ArenaRun<T, Brand>{};
        }
        T* const first = run_storage_<T>(right, count);
        build_copies_(first, count, fill);
        return ArenaArrayDoor::built_run_<T, Brand>(first, count);
    }

    // count elements in new bytes, at the alignment of T, as a run of the
    // brand.  make gives the element of each position as a value of T, from
    // the first position to the last, and the value builds the element in
    // its place, so no element copies or moves.  A count of zero gives the
    // empty run, takes no bytes and calls make no time.  A count past the
    // largest count of a View ends the process (run_storage_).  Complexity:
    // O(count) calls of make.
    template <class T, class Brand, class Make>
    [[nodiscard]] ArenaRun<T, Brand> build_run_(PlaceRight<Alloc> right, std::size_t count, Make& make) noexcept {
        if (count == 0) {
            return ArenaRun<T, Brand>{};
        }
        T* const first = run_storage_<T>(right, count);
        for (std::size_t position = 0; position != count; ++position) {
            ::new(static_cast<void*>(first + position))
                T(::foundation::linear::call_lent(make, RunStart{ElementCount{position}}));
        }
        return ArenaArrayDoor::built_run_<T, Brand>(first, count);
    }

    // count elements in new bytes, at the alignment of T, as a run of the
    // brand, that writer copies through a lease.  The bytes get no fill, so
    // each element takes the one write of the writer.  The check of the end
    // of the lease is one compare, and an element with no write, or a write
    // past the last one, ends the process.  A count of zero takes no bytes,
    // and the writer gets a lease of no element.  A count past the largest
    // count of a View ends the process (run_storage_).  Complexity: the
    // writes of the writer.
    template <class T, class Brand, class Writer>
    [[nodiscard]] ArenaRun<T, Brand> write_run_(PlaceRight<Alloc> right, std::size_t count, Writer& writer) noexcept {
        T* const first = count == 0 ? nullptr : run_storage_<T>(right, count);
        ArenaWriteLease<T> lease{first, count};
        ::foundation::linear::call_lent(writer, lease);
        if (!lease.is_fully_written_()) [[unlikely]] {
            refuse_written_arena_run_(count, lease.remaining_, lease.refused_);
        }
        if (count == 0) {
            return ArenaRun<T, Brand>{};
        }
        return ArenaArrayDoor::built_run_<T, Brand>(first, count);
    }

    // The bytes of count elements of T, above zero, at the alignment of T.  A
    // count past the largest count of a View ends the process.  The callers
    // give counts of run time from their data, so no type holds the bound.
    // The check runs one time for each run, before the loop of the caller,
    // and its refusal is cold and out of line.
    template <class T>
    [[nodiscard, gnu::always_inline]] T* run_storage_(PlaceRight<Alloc> const& right, std::size_t count) noexcept {
        if (count > max_view_count(sizeof(T))) [[unlikely]] {
            refuse_arena_array_(count, sizeof(T));
        }
        std::size_t const bytes =
            checked_mul(count, sizeof(T)).expect("the bytes of an array below the largest View fit in size_t");
        return static_cast<T*>(bump_(right, bytes, alignof(T)));
    }

    // The bump: bytes bytes at the alignment, from the current block.  bytes
    // is above zero and at most __PTRDIFF_MAX__, and the alignment is a power
    // of two, so the rounding below does not wrap.  An arena with no block has
    // an end of zero, so its first request takes the cold path.  Only the cold path
    // takes storage from the heap, so only it gets the right.
    [[nodiscard, gnu::always_inline]] void* bump_(PlaceRight<Alloc> const& right, std::size_t bytes,
                                                  std::size_t alignment) noexcept {
        std::uintptr_t const base = __builtin_bit_cast(std::uintptr_t, cur_block_);
        std::uintptr_t const aligned_address = arena_aligned_(base + offset_, alignment);
        std::size_t const aligned = aligned_address - base;
        if (aligned + bytes <= end_offset_) [[likely]] {
            std::byte* const storage = cur_block_ + aligned;
            offset_ = aligned + bytes;
            bump_unpoison_(storage, bytes);
            return storage;
        }
        return bump_slow_(hand_on_(right), bytes, alignment);
    }

    // The bytes from the first block after the current block that holds the
    // request, or from a new block at the end of the list.
    [[nodiscard, gnu::cold, gnu::noinline, gnu::returns_nonnull]] void*
    bump_slow_(PlaceRight<Alloc> right, std::size_t bytes, std::size_t alignment) noexcept;

    // Makes the first block from first_index that holds needed bytes the
    // current block.
    void enter_block_(PlaceRight<Alloc> right, std::uint32_t first_index, std::size_t needed) noexcept;

    // Takes the first block of block_size bytes for an arena with no block, or gives the
    // reason of the heap and leaves the arena as it was.  It has no mark cold: an owner calls
    // it on its usual path and fills the arena then, and GCC counts the code around a cold
    // call as cold too.
    [[nodiscard]] Result<Unit, ::foundation::alloc::AllocError> try_take_block_(PlaceRight<Alloc> right) noexcept;

    // The same for a thread that fills the first filled_now bytes of the block now and that can wait
    // (try_take_huge_storage_ of foundation/core/Storage.h).
    [[nodiscard]] Result<Unit, ::foundation::alloc::AllocError> try_take_block_(PlaceRight<Alloc> right, Block block,
                                                                                ByteCount filled_now) noexcept;

    // Counts the new block of bytes bytes whose storage stands at the end of the list.
    void count_block_(std::size_t bytes) noexcept;

    // Makes the block at index the current block, from its first byte.
    void make_current_(std::uint32_t index) noexcept;

    // The hot fields, read on each bump, share one cache line.
    std::byte* cur_block_ = nullptr;
    std::size_t offset_ = 0;
    std::size_t end_offset_ = 0;

    // The cold fields, read on the cold path and by the query.
    std::size_t block_size_ = 0;
    std::size_t retained_bytes_ = 0;
    // The slots of the objects of the arena that own a share, the last one first.
    KeptEntry* kept_ = nullptr;
    still_owner::BumpArenaState state_{};
};

// The one builder of a BumpArena: mint_bump_arena, with_bump_arena and
// mint_box of a BumpArena call it.  The arena is a prvalue, so the caller
// builds it in place by guaranteed elision.
struct BumpArenaDoor final : ::foundation::NoObject<BumpArenaDoor> {
    template <ArenaBrand Brand>
    [[nodiscard]] static BumpArena<Brand> open(ArenaBlockSize block_size) noexcept {
        return BumpArena<Brand>{block_size};
    }
};

}  // namespace detail

// The most bytes that one make of T takes out of a block of an arena: the object, one entry for each
// slot in it that owns a share, and the bytes that the alignment of each one can skip.  A program that
// sizes a block for its objects adds this for each object.
template <RefTarget T>
inline constexpr ByteCount most_bytes_of_make{
    sizeof(T) + alignof(T) + detail::kept_slot_count_v<T> * (sizeof(detail::KeptEntry) + alignof(detail::KeptEntry))};

// The position of one object of T in one BumpArena of the brand: the
// identity of the arena, the block of the object and its offset in that
// block.  It holds no address, so the body of a frame door can give it out
// as plain data (FrameResult of foundation/core/Choice.h), and the arena
// gives the object back after the frame.  Two arenas of one family tag share
// the brand, so the identity tells them apart.  Only the arena that holds the
// object makes a position of it (position_of), and only that arena gives the
// object of a position (at).
template <RefTarget T, ArenaBrand Brand>
class ArenaPosition final {
public:
    [[nodiscard]] friend constexpr bool operator==(ArenaPosition const& left, ArenaPosition const& right) noexcept {
        return left.arena_ == right.arena_ && left.block_ == right.block_ && left.offset_ == right.offset_;
    }

private:
    friend class BumpArena<Brand>;

    constexpr ArenaPosition(Identity arena, Index<detail::BumpArenaCore::max_blocks> block,
                            Quantity<unit::Byte, std::size_t> offset) noexcept
        : arena_{arena}, block_{block}, offset_{offset} {}

    Identity arena_;
    Index<detail::BumpArenaCore::max_blocks> block_;
    Quantity<unit::Byte, std::size_t> offset_;
};

// The reason of each deleted door of an arena for a temporary arena or epoch.
#define CRUCIBLE_ARENA_TEMPORARY_REFUSAL                                                                       \
    "a temporary arena gives back its blocks at the end of the statement, and an epoch lives in the frame of " \
    "with_epoch: take the arena or the epoch by reference"

// The doors make, array, build_array and write_array of a BumpArena, with
// their twins.  Arena is the class of the doors, and it derives from this
// class, befriends it and lends it its core through lend_core_().
// ArenaOfBrand admits only BumpArena, so no other class gets the doors.  Each
// door takes the arena by a parameter that
// CRUCIBLE_LIFETIMEBOUND marks, so the rule view-escape refuses a return of a
// Ref or a run of a local arena, and a temporary arena binds to the deleted
// twin of the door.  The class has no member, so it takes no byte of the arena.
template <class Arena, class Brand>
    requires ArenaOfBrand<Arena, Brand>
class ArenaBuilds {
public:
    // One T that the arguments build in new bytes of the arena, at the
    // alignment of T, as a Ref of the brand of the arena.
    template <class T, class Marker, class... Args>
        requires ArenaMakes<T, Brand, Marker, Args...> && ArenaKeeps<T, Brand>
    [[nodiscard]] Ref<T, Brand> make(this Arena& self CRUCIBLE_LIFETIMEBOUND, Marker allocation,
                                     Args&&... args) noexcept {
        return self.lend_core_().template make_<Brand, T>(allocation, static_cast<Args&&>(args)...);
    }

    // A T that holds a borrow of a different owner binds to this overload, so
    // the refusal gives its reason (objects of an arena).
    template <class T, class Marker, class... Args>
        requires ArenaMakes<T, Brand, Marker, Args...> && (!ArenaKeeps<T, Brand>)
    void make(this Arena& self, Marker, Args&&...) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // A T that holds a linear value binds to this overload, so the refusal
    // gives its reason (CanMakeInArena).
    template <class T, class Marker, class... Args>
        requires MakesLinearInArena<T, Marker, Args...>
    void make(this Arena& self, Marker, Args&&...) = delete(
        "an arena ends no object, so a linear value that make builds in it ends with no consume: keep the linear "
        "value with its consumer, or in an owner whose end consumes it");

    template <class T, class... Rest>
    void make(this Arena&& self, Rest&&...) = delete(CRUCIBLE_ARENA_TEMPORARY_REFUSAL);

    // count copies of fill in new bytes of the arena, at the alignment of T,
    // as a run of the brand of the arena.  A count of zero gives the empty
    // run and takes no bytes.  A count past the largest count of a View ends
    // the process.  Complexity: O(count).
    template <class T, class Marker>
        requires CanFillArenaArray<T, Marker> && ArenaKeeps<T, Brand>
    [[nodiscard]] ArenaRun<T, Brand> array(this Arena& self CRUCIBLE_LIFETIMEBOUND, Marker allocation,
                                           std::size_t count, T const& fill) noexcept {
        return self.lend_core_().template fill_<T, Brand>(allocation, count, fill);
    }

    // A T that holds a borrow of a different owner binds to this overload, so
    // the refusal gives its reason (objects of an arena).
    template <class T, class Marker>
        requires CanFillArenaArray<T, Marker> && (!ArenaKeeps<T, Brand>)
    void array(this Arena& self, Marker, std::size_t, T const&) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    template <class T, class Marker>
    void array(this Arena&& self, Marker, std::size_t, T const&) = delete(CRUCIBLE_ARENA_TEMPORARY_REFUSAL);

    // count elements in new bytes of the arena, at the alignment of T, as a
    // run of the brand of the arena.  make gives the element of each
    // position as a value of T, from the first position to the last, and
    // the value builds the element in its place.  So a run can hold an
    // element that does not copy from a const object, such as a class that
    // holds a Link.  A count of zero gives the empty run and calls make no
    // time.  A count past the largest count of a View ends the process.
    // Complexity: O(count) calls of make.
    template <class T, class Marker, class Make>
        requires CanBuildArenaArray<T, Marker, Make> && ::foundation::linear::HoldsNoLinearValue<Make>
              && ArenaKeeps<T, Brand>
    [[nodiscard]] ArenaRun<T, Brand> build_array(this Arena& self CRUCIBLE_LIFETIMEBOUND, Marker allocation,
                                                 ElementCount count, Make&& make) noexcept {
        ::foundation::linear::lend_kept(make);
        return self.lend_core_().template build_run_<T, Brand>(allocation, count.raw(), make);
    }

    // A T that holds a borrow of a different owner binds to this overload, so
    // the refusal gives its reason (objects of an arena).
    template <class T, class Marker, class Make>
        requires CanBuildArenaArray<T, Marker, Make> && ::foundation::linear::HoldsNoLinearValue<Make>
                  && (!ArenaKeeps<T, Brand>)
    void build_array(this Arena& self, Marker, ElementCount, Make&&) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // A make that holds a linear value by value binds to this overload, so
    // the refusal gives its reason.  The overload tests no call, as the twin
    // of call_lent does: CanBuildArenaArray refuses a linear make.
    template <class T, class Marker, class Make>
        requires(!::foundation::linear::HoldsNoLinearValue<Make>)
    void build_array(this Arena& self, Marker, ElementCount, Make&&) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class T, class Marker, class Make>
    void build_array(this Arena&& self, Marker, ElementCount, Make&&) = delete(CRUCIBLE_ARENA_TEMPORARY_REFUSAL);

    // count elements in new bytes of the arena, at the alignment of T, as a
    // run of the brand of the arena, that writer copies through an
    // ArenaWriteLease, in order.  The arena gives the elements no fill, so a
    // run that the writer copies from a different run takes one write of
    // each element and not two.  A writer that leaves an element with no
    // write, or that gives an element past the last one, ends the process
    // when it returns: one compare at the end of the lease.  Complexity: the
    // writes of the writer.
    template <class T, class Marker, class Writer>
        requires CanFillArenaArray<T, Marker> && ::foundation::linear::LentNothrowCall<Writer&, ArenaWriteLease<T>&>
              && ArenaKeeps<T, Brand>
    [[nodiscard]] ArenaRun<T, Brand> write_array(this Arena& self CRUCIBLE_LIFETIMEBOUND, Marker allocation,
                                                 ElementCount count, Writer&& writer) noexcept {
        ::foundation::linear::lend_kept(writer);
        return self.lend_core_().template write_run_<T, Brand>(allocation, count.raw(), writer);
    }

    // A T that holds a borrow of a different owner binds to this overload, so
    // the refusal gives its reason (objects of an arena).
    template <class T, class Marker, class Writer>
        requires CanFillArenaArray<T, Marker> && ::foundation::linear::LentNothrowCall<Writer&, ArenaWriteLease<T>&>
                  && (!ArenaKeeps<T, Brand>)
    void write_array(this Arena& self, Marker, ElementCount, Writer&&) = delete(CRUCIBLE_ARENA_KEEPS_REFUSAL);

    // A writer that holds a linear value by value binds to this overload, so
    // the refusal gives its reason.  The overload tests no call, as the twin
    // of call_lent does.
    template <class T, class Marker, class Writer>
        requires CanFillArenaArray<T, Marker> && (!::foundation::linear::HoldsNoLinearValue<Writer>)
    void write_array(this Arena& self, Marker, ElementCount, Writer&&) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    template <class T, class Marker, class Writer>
    void write_array(this Arena&& self, Marker, ElementCount, Writer&&) = delete(CRUCIBLE_ARENA_TEMPORARY_REFUSAL);
};

// An arena of the brand (brands of an arena above).  It cannot copy or move,
// because each Ref of it names its blocks.  Only the door builds it.  Its
// doors make, array and build_array come from ArenaBuilds.
template <ArenaBrand Brand>
class[[= owns_its_storage{}]][[= ::foundation::brand::branded_arena{}]] BumpArena final
    : public ArenaBuilds<BumpArena<Brand>, Brand> {
public:
    using brand_type = Brand;

    // The count of blocks that one arena can hold, and the alignment of each.
    static constexpr std::uint32_t max_blocks = detail::BumpArenaCore::max_blocks;
    static constexpr std::size_t block_alignment = detail::BumpArenaCore::block_alignment;

    BumpArena(BumpArena const&) = delete("a BumpArena owns its blocks alone: a copy would free them two times");
    BumpArena& operator=(BumpArena const&) = delete("a BumpArena owns its blocks alone: a copy would free them two "
                                                    "times");
    BumpArena(BumpArena&&) = delete("a Ref of a BumpArena names its blocks: build a new arena instead");
    BumpArena& operator=(BumpArena&&) = delete("a Ref of a BumpArena names its blocks: build a new arena instead");
    ~BumpArena() = default;

    // The bytes of each block that the arena holds.
    [[nodiscard]] std::size_t retained_bytes() const noexcept { return core_.retained_bytes_; }

    // Takes the first block of the arena now, or gives the AllocError of its storage (the
    // fallible doors of foundation/alloc/Layout.h).  So a caller that goes on when the host
    // has no memory asks here.  The objects then ask the heap for nothing as long as they fit
    // in the block, each with the bytes in front of it that its alignment skips.  So the
    // caller gives block_size those bytes too: at most the alignment of the element for each
    // run, and most_bytes_of_make for each make.  The object that does not fit takes a second
    // block, and a host that refuses that one ends the process.
    //
    // A refusal leaves the arena with no block, and a later call asks again.  An arena that
    // holds a block takes none.  Complexity: at most one allocation.
    template <class Marker>
        requires AllocationCapability<Marker>
    [[nodiscard]] Result<Unit, ::foundation::alloc::AllocError> try_take_block(Marker allocation) & noexcept {
        return core_.try_take_block_(allocation);
    }

    // The same for a thread that fills the first filled_now bytes of the block right after the
    // call and that can wait, as the tag Block shows.  In a block of more than 2 MiB, these
    // bytes get huge pages where the host gives them, so their fill takes one page fault for
    // each 2 MiB in place of 512 (the huge pages of a take of foundation/alloc/Spans.h).
    //
    // The process holds the memory of these bytes from the call on.  So a caller that gives
    // other memory back in the middle of its fill names only the bytes that it fills before
    // that.  The pages lie near the calling thread, so the same thread fills the block.  Each
    // later block is a plain one.  Complexity: at most one allocation, and one page fault for
    // each 2 MiB of these bytes with no page.
    template <class Marker>
        requires AllocationCapability<Marker>
    [[nodiscard]] Result<Unit, ::foundation::alloc::AllocError> try_take_block(Marker allocation, Block block,
                                                                               ByteCount filled_now) & noexcept {
        return core_.try_take_block_(allocation, block, filled_now);
    }

    // The position of object in this arena, or no value when object lies in
    // no block of this arena.  A Ref of the brand comes only from an arena of
    // the brand, so an object in a block of this arena is an object that
    // this arena made.  Complexity: O(blocks), at most max_blocks.
    template <RefTarget T>
    [[nodiscard]] Option<ArenaPosition<T, Brand>> position_of(Ref<T, Brand> const& object) const noexcept {
        std::uintptr_t const address = __builtin_bit_cast(std::uintptr_t, object.operator->());
        for (std::uint32_t block = 0; block != core_.state_.count; ++block) {
            std::uintptr_t const first = __builtin_bit_cast(std::uintptr_t, core_.state_.blocks[block]);
            if (address >= first && address - first < core_.state_.bytes[block]) {
                return Option<ArenaPosition<T, Brand>>::some(ArenaPosition<T, Brand>{
                    identity_, Index<max_blocks>::check(block).expect("a block of the arena is below max_blocks"),
                    Quantity<unit::Byte, std::size_t>{address - first}});
            }
        }
        return Option<ArenaPosition<T, Brand>>{none};
    }

    // The object at position, as a Ref of the brand, or no value for a
    // position of another arena.  The arena keeps each block for its life,
    // so a position of this arena names the object that position_of read.
    // Complexity: O(1).
    template <RefTarget T>
    [[nodiscard]] Option<Ref<T, Brand>> at(this BumpArena& self CRUCIBLE_LIFETIMEBOUND,
                                           ArenaPosition<T, Brand> const& position) noexcept {
        if (!(position.arena_ == self.identity_)) [[unlikely]] {
            return Option<Ref<T, Brand>>{none};
        }
        std::byte* const bytes = self.core_.state_.blocks[position.block_.raw()] + position.offset_.raw();
        T& object = *__builtin_launder(static_cast<T*>(static_cast<void*>(bytes)));
        return Option<Ref<T, Brand>>::some(ArenaRefDoor::lend_<Brand>(object));
    }

    template <class T>
    void at(this BumpArena&& self, ArenaPosition<T, Brand> const&) =
        delete("a temporary arena gives back its blocks at the end of the statement");

private:
    friend struct detail::BumpArenaDoor;
    friend class ArenaBuilds<BumpArena, Brand>;

    explicit BumpArena(ArenaBlockSize block_size) noexcept : core_{block_size}, identity_{mint_identity()} {}

    // The core of the arena, for the doors of ArenaBuilds.
    [[nodiscard]] CRUCIBLE_INLINE detail::BumpArenaCore& lend_core_() noexcept { return core_; }

    detail::BumpArenaCore core_;
    // The identity of this arena, which each position of it carries.
    Identity identity_;
};

// The arena of a named arena tag, built in place by guaranteed elision, so a
// member or a local of the type takes it with no move.
template <class Tag, class... Refused>
    requires NamedArenaTag<Tag> && (sizeof...(Refused) == 0)
[[nodiscard]] BumpArena<Tag> mint_bump_arena(ArenaBlockSize block_size) noexcept {
    return detail::BumpArenaDoor::open<Tag>(block_size);
}

// The arena type of a Box of a named arena tag.
template <class T>
concept BoxedArena = requires { typename T::brand_type; }
                  && std::same_as<T, BumpArena<typename T::brand_type>> && NamedArenaTag<typename T::brand_type>;

// A Box of the arena of a named arena tag.  The Box builds the arena from the
// door in its heap storage, with no move.
template <class T, class Marker>
    requires BoxedArena<T> && AllocationCapability<Marker>
[[nodiscard]] Box<T> mint_box(Marker allocation, ArenaBlockSize block_size) noexcept {
    return Box<T>{detail::BoxDoor::key(), static_cast<Marker&&>(allocation), detail::BoxBuild{},
                  [block_size]() noexcept { return detail::BumpArenaDoor::open<typename T::brand_type>(block_size); }};
}

namespace detail {

// The result of the body of with_bump_arena.
template <class Body, class Brand>
using bump_scope_result_t = ::foundation::linear::lent_result_t<Body&&, BumpArena<Brand>&>;

}  // namespace detail

// A result of the body of with_bump_arena: void, or a value that borrows only
// from calls (BorrowsOnlyFromCalls of foundation/core/Choice.h) and holds no
// value of the brand of the scope (LeavesScope of foundation/core/ScopeMint.h).
// The arena ends at the end of the scope, so a borrow of it would dangle.  A loan
// of the arena of an outer scope stays good, because no value that names a call
// leaves the door of that call.
template <class Given, class Brand>
concept BumpScopeResult = std::is_void_v<Given> || (BorrowsOnlyFromCalls<Given> && LeavesScope<Given, Brand>);

// The body of with_bump_arena: it takes the arena of the scope by reference
// with no throw, it holds no linear value by value, because the door calls it
// and a call is no consume, and its result leaves the scope.  The arena ends
// at the end of the scope, so the body stores no borrow outside the scope
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h): a View of a run
// that a capture keeps would dangle.  The gate of the body also stands alone,
// on Body itself, so the constraints of the door contain those of its refusal
// of the result, which states the gate alone.
template <class Body, class Brand>
concept BumpScopeBody =
    ::foundation::linear::LentNothrowCall<Body&&, BumpArena<Brand>&> && ::foundation::linear::HoldsNoLinearValue<Body>
    && BumpScopeResult<detail::bump_scope_result_t<Body, Brand>, Brand> && StoresNoBorrowOutside<Body>;

// A body whose result does not leave the scope of an arena of the brand.
template <class Body, class Brand>
concept RefusedBumpScopeBody =
    ::foundation::linear::LentNothrowCall<Body&&, BumpArena<Brand>&> && ::foundation::linear::HoldsNoLinearValue<Body>
    && (!BumpScopeResult<detail::bump_scope_result_t<Body, Brand>, Brand>);

// Calls body with an arena of the scope brand of this call site, and gives
// the result of body.  The arena lives in the frame of the door and ends
// after the body.  The capability is the authority to allocate the blocks of
// the arena.  The pack refuses each explicit argument, so no caller names
// the brand.
template <class... Refused, class Marker, class Body, CRUCIBLE_CALL_LIFE(Fresh, Body)>
    requires NamesNoArgument<Refused...> && AllocationCapability<Marker> && BumpScopeBody<Body, Fresh>
scope_result_t<Fresh, detail::bump_scope_result_t<Body, Fresh>>
with_bump_arena(Marker /*allocation*/, ArenaBlockSize block_size, Body&& body) noexcept {
    BumpArena<Fresh> arena = detail::BumpArenaDoor::open<Fresh>(block_size);
    return ::foundation::linear::call_lent(static_cast<Body&&>(body), arena);
}

// A body that holds no linear value and that the door refuses binds to this
// overload, so the refusal gives its reason: its result does not leave the
// scope, or it does not take the arena with no throw.  The overload states the
// gate alone and reads no call of the body.  For a correct body the door and
// the overload bind, and the compiler takes the door, because its constraints
// contain those of the overload.  So a call of the door instantiates its body
// one time (FrameBody of foundation/core/Region.h).
template <class... Refused, class Marker, class Body, CRUCIBLE_CALL_LIFE(Fresh, Body)>
    requires NamesNoArgument<Refused...> && AllocationCapability<Marker>
              && ::foundation::linear::HoldsNoLinearValue<Body>
void with_bump_arena(Marker allocation, ArenaBlockSize block_size, Body&& body) =
    delete("a body of with_bump_arena takes the arena with no throw, and the end of the scope of with_bump_arena "
           "ends the arena, so the result of the body holds no reference and no address, and it names no brand of "
           "the arena: give a plain value, or a Ref of the arena of an outer scope");

// A body that holds a linear value by value binds to this overload, so the
// refusal gives its reason.  The overload tests no call, as the twin of
// call_lent does, so it reads no call of a correct body.
template <class... Refused, class Marker, class Body, CRUCIBLE_CALL_LIFE(Fresh, Body)>
    requires NamesNoArgument<Refused...> && AllocationCapability<Marker>
              && (!::foundation::linear::HoldsNoLinearValue<Body>)
void with_bump_arena(Marker allocation, ArenaBlockSize block_size, Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A body that can store a borrow outside the scope binds to this overload, so
// the refusal gives its reason.  The test of the store comes first, so the
// overload reads no call of a correct body.  Its constraints contain those of
// the overload of the result, so a body that stores and gives a result that
// leaves binds to this one.
template <class... Refused, class Marker, class Body, CRUCIBLE_CALL_LIFE(Fresh, Body)>
    requires NamesNoArgument<Refused...> && AllocationCapability<Marker> && (!StoresNoBorrowOutside<Body>)
              && ::foundation::linear::HoldsNoLinearValue<Body>
              && ::foundation::linear::LentNothrowCall<Body&&, BumpArena<Fresh>&>
              && BumpScopeResult<detail::bump_scope_result_t<Body, Fresh>, Fresh>
void with_bump_arena(Marker allocation, ArenaBlockSize block_size, Body&& body) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

}  // namespace foundation::core
