#pragma once

// The holder of a keyed owner: one object that owns an owner and the one key
// of its frames.
//
//   Keyed<HeapArray<T, Align>, Brand>     holds a HeapArray
//   Keyed<MaskedArray<T, Align>, Brand>   holds a MaskedArray
//   Keyed<FixedArray<T, N>, Brand>        holds a FixedArray with no key
//   Keyed<FixedHeapArray<T, N, Align>, Brand>
//                                         holds a FixedHeapArray with no key
//
// A body of a frame of an owner can reach the owner through a second name, and
// code in the body could then open a second frame of it, or give it new
// storage.  The storage of the lent element then goes back to the allocator
// while the body holds a reference into it.  A holder keeps its owner and its
// key as private members, and each door of it opens only its own owner.  No
// door takes a key from its caller, and no member gives the key out.  So a
// second key opens nothing, and a second holder opens only its own owner.
//
// Holder
//   A holder does not copy and does not move.  A class holds one as a member,
//   and a function holds one as a local:
//     Keyed<HeapArray<T>, Brand> holder{}
//                       the holder of the default owner: an empty heap array,
//                       or a FixedArray of value-initialized elements
//     Keyed<HeapArray<T>, Brand> holder{std::move(array)}
//                       the holder takes the storage of the array
//     Keyed<FixedHeapArray<T, N>, Brand> holder{fixed_heap_array_owner<T, N>, alloc, fill}
//                       the holder builds the owner of a maker in place, so an
//                       owner that does not move has a holder
//     auto holder = mint_keyed(fixed_array_owner<T, N>)
//                       a local holder with the fresh brand of its call site
//                       (the mint at the end of this header)
//   The holder adds no logic of an array: each door calls the door of the
//   owner that it holds.  A heap array lends a plain element in place only to
//   its holder: the holder is a friend of the array, and its element door
//   calls the private slot door of the array.
//
// Gate
//   The key is a data member of the holder.  So the walk of the gate
//   (ReachesNoLoanKey of foundation/core/Frame.h) finds the key in each object
//   that holds the holder: the holder itself, the object of a member function
//   that holds it as a member, and each object that points to one of them.
//   Each door that takes a body refuses a body that reaches the key.  So no
//   body reaches its own holder, also through a reference to const, and no
//   code in a body opens a second door of it.  A body reads what it needs of
//   the holder before the door, and captures the value.
//
// Key brand
//   The key has the brand of a private member class of the holder.  No code
//   outside the holder names that class.  So no root door, no mint and no
//   parameter outside the holder has the type of the key.  The gate cannot
//   tell one holder of a class from a second holder of the same class, so it
//   refuses a body that reaches either.  Two holders with two brands, or with
//   two owner types, are two classes: a body of a door of one can capture the
//   other and open its frame.  So each holder member of one class takes a
//   brand of its own, when a body of one must reach a second one.  A local
//   holder takes the fresh brand of its mint call, so two mint calls give two
//   classes with no named brand.
//
// Erased object
//   The gate of the key reads types, and an erased object, such as a CallRef,
//   an ErasedAddress or a pointer to void, hides the type behind it (the
//   erased object of foundation/core/Frame.h).  So each door that takes a body
//   also refuses a body that reaches an erased object, and a holder refuses an
//   element type that reaches one: a body with no capture could get the
//   holder back from the element that the door lends.
//
// What a holder does not close
//   The gates read the types that a body captures.  They read no cast in the
//   code of the body, and no type of this header refuses a cast.
//   - A body can capture a reference to a base class of the object which
//     holds the holder, and cast it down to that object.  A cast from a base
//     class to a derived class stops no compile.  The kind downcast of the
//     plugin rule proof-routes gives a record for it outside the base, and
//     guard check refuses the record at the gate.
//   - A cast of a pointer to void that a variable keeps, and a cast of a
//     pointer to member, are open: no type and no rule refuses a body that
//     reaches its holder through one of them.
//   - A read gives a borrow of the storage out of its call, and replace and
//     take free that storage.  The reads take no key, and no type of this
//     header ends such a borrow before the write.
//   Three forms of a key stand beside the holder, and a holder closes none of
//   them:
//   - A keyed FixedArray and a keyed FixedHeapArray take the brand of their
//     key as a class argument, and their doors take the key from the caller
//     (foundation/core/Array.h, foundation/core/FixedHeapArray.h).
//   - mint_held_key of foundation/core/KeyedMint.h gives a key of a held
//     brand to the class that builds its proof.  The replay context of a
//     Vigil holds such a key beside its state, and its door takes the key.
//   - A root door mints a key of a named brand.  Such a key opens no holder,
//     because the brand of the key of a holder is private.
//
// Reads, with no key
//   size(), view()      as the owner gives them: each element is const
//   at_masked(key)      of a MaskedArray: the const element at
//                       key & (count - 1)
//   get(position)       of a HeapArray: an Option of a Ref of the const
//                       element, with the code of get of the HeapArray, and
//                       the loop `for (x : holder)`
//   at(index)           of a FixedArray or of a FixedHeapArray: the const
//                       element at a proven index
//
// Value reads and value writes, of an element that copies by its bytes
//   read(position)      of a HeapArray, a FixedArray or a FixedHeapArray: an
//                       Option of the copy of the element at position, and
//                       no value at or past the count
//   read(index)         of a FixedArray or of a FixedHeapArray: the copy of
//                       the element at a proven index
//   read_masked(key)    of a MaskedArray: the copy of the element at
//                       key & (count - 1)
//   write(position, value), write(index, value), write_masked(key, value)
//                       the element at the place becomes value, through the
//                       value door of the owner.  A position at or past the
//                       count of a HeapArray ends the process
//   A copy gives no borrow of the storage of the holder (the value reads in
//   the class).  An element that does not copy by its bytes has none of them.
//
// Doors
//   holder.with_view(body)
//                       of each kind: body gets the View of the const
//                       elements for the time of the call
//   holder.indices()    of a FixedArray or of a FixedHeapArray: each Index<N>
//                       in order, with no borrow
//   holder.with_masked(key, body)
//                       of a MaskedArray: body gets the element at
//                       key & (count - 1) in place, as T&
//   holder.with_element(position, on_some, on_none)
//                       of a HeapArray: on_some gets the element at a position
//                       below size() in place, as T&, and on_none runs at or
//                       past it
//   holder.with_element(index, body)
//                       of a FixedArray or of a FixedHeapArray: body gets the
//                       element at a proven index in place, as T&
//   holder.with_mut(body)
//                       of a FixedArray or of a FixedHeapArray: body gets the
//                       ViewMut of the elements in place, with the scope brand
//                       of the call
//   holder.fill(value)  of the two heap arrays: each element becomes value
//   holder.replace(std::move(fresh))
//                       of the two heap arrays: the holder takes the storage
//                       of fresh, and the old elements end after the holder
//                       holds fresh
//   holder.take()       of the two heap arrays: the holder gives its array
//                       back and is empty.  It keeps its key, so replace gives
//                       it storage again
// The result of a body holds no borrow, so no reference to an element leaves
// its door.  A holder has no exchange and no update.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Frame.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace detail {

// The kinds of the owners that a holder has doors for.
enum class KeyedOwnerKind : unsigned char {
    none,
    heap_array,
    masked_array,
    fixed_array,
    fixed_heap_array,
};

template <class Owner>
inline constexpr KeyedOwnerKind keyed_owner_kind_v = KeyedOwnerKind::none;
template <class T, std::size_t Align>
inline constexpr KeyedOwnerKind keyed_owner_kind_v<HeapArray<T, Align>> = KeyedOwnerKind::heap_array;
template <class T, std::size_t Align>
inline constexpr KeyedOwnerKind keyed_owner_kind_v<MaskedArray<T, Align>> = KeyedOwnerKind::masked_array;
template <class T, std::size_t N>
inline constexpr KeyedOwnerKind keyed_owner_kind_v<FixedArray<T, N, Unkeyed>> = KeyedOwnerKind::fixed_array;
template <class T, std::size_t N, std::size_t Align>
inline constexpr KeyedOwnerKind keyed_owner_kind_v<FixedHeapArray<T, N, Align, Unkeyed>> =
    KeyedOwnerKind::fixed_heap_array;

// The count of the elements of a FixedArray owner or of a FixedHeapArray
// owner, and dynamic_extent for each other owner.
template <class Owner>
inline constexpr std::size_t keyed_owner_extent_v = dynamic_extent;
template <class T, std::size_t N>
inline constexpr std::size_t keyed_owner_extent_v<FixedArray<T, N, Unkeyed>> = N;
template <class T, std::size_t N, std::size_t Align>
inline constexpr std::size_t keyed_owner_extent_v<FixedHeapArray<T, N, Align, Unkeyed>> = N;

// The index of the element door of a holder of a FixedArray or of a
// FixedHeapArray: the Index<N> of the array, and a class that no caller builds
// for each other owner.  Its one constructor is private.  The seal makes its
// assignment user-provided, so no copy of bytes builds it.
class NoKeyedIndex final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr NoKeyedIndex() noexcept = default;
};
template <class Owner>
struct keyed_owner_index_ {
    using type = NoKeyedIndex;
};
template <class T, std::size_t N>
struct keyed_owner_index_<FixedArray<T, N, Unkeyed>> {
    using type = Index<N>;
};
template <class T, std::size_t N, std::size_t Align>
struct keyed_owner_index_<FixedHeapArray<T, N, Align, Unkeyed>> {
    using type = Index<N>;
};

}  // namespace detail

// An owner that a holder has doors for: a HeapArray, a MaskedArray, or a
// FixedArray or a FixedHeapArray with no key.
template <class Owner>
concept KeyedOwner = detail::keyed_owner_kind_v<Owner> != detail::KeyedOwnerKind::none;

// The four kinds of an owner of a holder.  Each one is a concept, so a door
// of a holder is more constrained than its refused twin, and a body that
// passes binds to the door.
template <class Owner>
concept HoldsHeapArray = detail::keyed_owner_kind_v<Owner> == detail::KeyedOwnerKind::heap_array;
template <class Owner>
concept HoldsMaskedArray = detail::keyed_owner_kind_v<Owner> == detail::KeyedOwnerKind::masked_array;
template <class Owner>
concept HoldsFixedArray = detail::keyed_owner_kind_v<Owner> == detail::KeyedOwnerKind::fixed_array;
template <class Owner>
concept HoldsFixedHeapArray = detail::keyed_owner_kind_v<Owner> == detail::KeyedOwnerKind::fixed_heap_array;

// An owner with the count of its elements in its type: a FixedArray or a
// FixedHeapArray with no key.  A holder has one set of doors for the two: the
// element door at a proven index, the frame door of the run and the read at a
// proven index.  The concept is one atom, so each door and its refused twins
// order as they do for one kind.
template <class Owner>
concept HoldsFixedRun = detail::keyed_owner_extent_v<Owner> != dynamic_extent;

// The owner that a maker gives to a holder for the arguments of its build:
// the owner with no key that the maker builds for the proof of Unkeyed.
template <class Make, class... Arguments>
using held_owner_t = std::invoke_result_t<Make const&, MintedBrand<Unkeyed>, Arguments&&...>;

// A maker of the owner of a holder for the arguments: a stateless callable
// that holds no linear value, takes the proof of Unkeyed and the arguments
// with no throw, and gives an owner that a holder has doors for, as a prvalue.
// The makers of the keyed owners are such makers, such as fixed_array_owner of
// foundation/core/Array.h.
template <class Make, class... Arguments>
concept HeldOwnerMake = std::is_empty_v<Make> && ::foundation::linear::HoldsNoLinearValue<Make>
                     && std::is_nothrow_invocable_v<Make const&, MintedBrand<Unkeyed>, Arguments&&...>
                     && KeyedOwner<held_owner_t<Make, Arguments...>>;

// The arms of the element door of a holder of a HeapArray: on_some takes the
// element and on_none takes nothing, with no throw, and the two give one type
// that holds no borrow.  The arms and the element reach no key of the brand,
// hold no linear value by value and store no borrow outside the call.
template <class OnSome, class OnNone, class T, class Brand>
concept KeyedElementArms =
    std::is_nothrow_invocable_v<OnSome&&, T&> && std::is_nothrow_invocable_v<OnNone&&>
    && std::same_as<detail::body_result_t<OnSome&&, T&>, std::invoke_result_t<OnNone&&>>
    && HoldsNoBorrow<std::invoke_result_t<OnNone&&>> && ReachesNoLoanKey<OnSome, Brand>
    && ReachesNoLoanKey<OnNone, Brand> && ReachesNoLoanKey<T, Brand> && ::foundation::linear::HoldsNoLinearValue<OnSome>
    && ::foundation::linear::HoldsNoLinearValue<OnNone> && ArmsStoreNoBorrowOutside<OnSome, OnNone>;

// The call of a body of the read door of a holder: it takes the View of the
// const elements with no throw, and its result is void, or a value that holds
// no borrow and fits a Record.  So no View and no reference of the run leaves
// the door.
template <class Body, class Run>
concept KeyedViewCallable = std::is_nothrow_invocable_v<Body&&, Run>
                         && (std::is_void_v<detail::body_result_t<Body&&, Run>>
                             || (HoldsNoBorrow<detail::body_result_t<Body&&, Run>>
                                 && RecordElement<std::remove_cv_t<detail::body_result_t<Body&&, Run>>>));

// The body of the read door of a holder: a call of KeyedViewCallable that
// passes the gates of a keyed frame body (KeyedFrameGates of
// foundation/core/Array.h).  It reaches no key of the brand, holds no linear
// value by value and stores no borrow outside the door.
template <class Body, class T, class Brand, class Run>
concept KeyedViewBody = KeyedFrameGates<Body, T, Brand> && KeyedViewCallable<Body, Run>;

// The holder of an owner and of the one key of its frames (the head of this
// header).  The declaration of the template stands in foundation/core/Array.h,
// because the heap arrays name the holder as a friend.
template <class Owner, class Brand>
class [[nodiscard]][[= ::foundation::transfer::by_arguments<0>{}]][[= loan_key_mark{}]] Keyed final {
    static_assert(KeyedOwner<Owner>, "a keyed holder holds a HeapArray, a MaskedArray, or a FixedArray or a "
                                     "FixedHeapArray with no key");
    static_assert(IsKeyBrand<Brand> && !IsDispatchBrand<Brand>,
                  "the brand of a keyed holder is a named class or the fresh brand of mint_keyed, and no dispatch "
                  "brand: only the dispatch door mints a key of a dispatch brand");
    static_assert(!HeldKeyBrand<Brand>,
                  "the brand of a keyed holder names no key_proof: the holder mints its one key itself, and no other "
                  "code mints a key for it");

    using T = typename Owner::element_type;
    using index_type_ = typename detail::keyed_owner_index_<Owner>::type;

    static constexpr std::size_t extent_ = detail::keyed_owner_extent_v<Owner>;

    // The View that the read door lends: the const elements of the owner.
    using run_type_ = View<T const, extent_>;

    static_assert(DroppablePayload<T>, "a keyed holder ends the elements of its owner, so an element is droppable");
    static_assert(ReachesNoErasedObject<T>, CRUCIBLE_ERASED_ELEMENT_REFUSAL);

    // The brand of the key of this holder.  It is private, so no code outside
    // the holder names the type of the key.
    struct key_brand final {};

    Owner owner_{};
    // The one key of owner_.  It is empty, so it takes no byte.  No member
    // gives it out, and no door takes a key, so its one reader is the walk of
    // the gate.
    [[no_unique_address]] LoanKey<key_brand> key_{KeyedMintFrameKeyDoor::key_()};

public:
    using owner_type = Owner;
    using element_type = T;
    using brand_type = Brand;

    // The holder of the default owner: an empty heap array, or a FixedArray
    // of value-initialized elements.  A FixedHeapArray has no default owner.
    constexpr Keyed() noexcept
        requires std::is_nothrow_default_constructible_v<Owner>
    = default;

    // The holder of the storage of owner.  A heap array is empty after the
    // call.  A FixedHeapArray does not move, so its holder builds it in place
    // from its maker.  Complexity: the move of the owner.
    constexpr explicit Keyed(Owner&& owner) noexcept
        requires std::is_nothrow_move_constructible_v<Owner>
        : owner_{static_cast<Owner&&>(owner)} {}

    // The holder of the owner that make builds for the arguments.  The maker
    // gives the owner as a prvalue, and the holder builds it in place, so an
    // owner that does not move has a holder.  The holder gives the maker the
    // proof of Unkeyed (foundation/core/KeyedMint.h), which only the door of
    // the mint builds.  Complexity: the cost of the maker.
    template <class Make, class... Arguments>
        requires HeldOwnerMake<Make, Arguments...> && std::same_as<held_owner_t<Make, Arguments...>, Owner>
    constexpr explicit Keyed(Make const& make, Arguments&&... arguments) noexcept
        : owner_(make(KeyedMintFrameKeyDoor::proof_<Unkeyed>(), static_cast<Arguments&&>(arguments)...)) {}

    Keyed(Keyed const&) = delete("a keyed holder owns its owner and its one key alone: a copy would be a second key");
    Keyed& operator=(Keyed const&) =
        delete("a keyed holder owns its owner and its one key alone: a copy would be a second key");
    Keyed(Keyed&&) = delete("a keyed holder does not move, so a body of a door finds no second holder of its storage: "
                            "build it in its place, and give the storage of a heap array away with take()");
    Keyed& operator=(Keyed&&) = delete("a keyed holder does not move, so a body of a door finds no second holder of "
                                       "its storage: give a heap array new storage with replace(std::move(fresh))");

    [[nodiscard]] constexpr std::size_t size() const noexcept { return owner_.size(); }

    // Value reads
    //   A value read gives a copy of one element, and no borrow of the storage
    //   of the holder.  The element copies by its bytes (PlainPayload of
    //   foundation/core/Choice.h).  The copy holds only the borrow that the
    //   element holds, such as an address of other storage.  No route puts a
    //   borrow of the storage of the holder into an element: no door gives such
    //   a borrow out of a call, and no body of a door reaches the holder.  An
    //   element that does not copy by its bytes has no value read: read it
    //   through with_view or through an element door.

    // The copy of the element at position of a HeapArray, or no value at or
    // past size().  The read takes the window of one element of the run: the
    // window states that its first element is not null, so the match of the
    // window needs no test of the null address, and the read costs one
    // compare.  A Ref of the element would keep that test.  Complexity: one
    // compare.
    [[nodiscard]] CRUCIBLE_INLINE constexpr Option<T> read(std::size_t position) const noexcept
        requires HoldsHeapArray<Owner> && PlainPayload<T>
    {
        Option<View<T const, 1>> const found = owner_.view().template window<1>(position);
        return found.match(
            [](View<T const, 1> const& element) noexcept { return Option<T>::some(element.at(index<0>())); },
            [] noexcept { return Option<T>{none}; });
    }

    // The copy of the element at position of a FixedArray or of a
    // FixedHeapArray, or no value at or past the count.  Complexity: one
    // compare.
    [[nodiscard]] CRUCIBLE_INLINE constexpr Option<T> read(std::size_t position) const noexcept
        requires HoldsFixedRun<Owner> && PlainPayload<T>
    {
        Option<index_type_> const found = index_type_::check(position);
        return found.match(
            [&owner = owner_](index_type_ const& index) noexcept { return Option<T>::some(owner.at(index)); },
            [] noexcept { return Option<T>{none}; });
    }

    // The copy of the element at a proven index of a FixedArray or of a
    // FixedHeapArray.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE constexpr T read(index_type_ index) const noexcept
        requires HoldsFixedRun<Owner> && PlainPayload<T>
    {
        return owner_.at(index);
    }

    // The copy of the element at key & (count - 1) of a MaskedArray.  An empty
    // holder ends the process, as with_masked does.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE constexpr T read_masked(std::uint64_t key) const noexcept
        requires HoldsMaskedArray<Owner> && PlainPayload<T>
    {
        return owner_.at_masked(key);
    }

    // An element that does not copy by its bytes binds to these overloads, so
    // the refusal gives its reason.
    void read(std::size_t position) const noexcept
        requires(HoldsHeapArray<Owner> || HoldsFixedRun<Owner>) && (!PlainPayload<T>)
    = delete(CRUCIBLE_HOLDER_COPY_REFUSAL);
    void read(index_type_ index) const noexcept
        requires HoldsFixedRun<Owner> && (!PlainPayload<T>)
    = delete(CRUCIBLE_HOLDER_COPY_REFUSAL);
    void read_masked(std::uint64_t key) const noexcept
        requires HoldsMaskedArray<Owner> && (!PlainPayload<T>)
    = delete(CRUCIBLE_HOLDER_COPY_REFUSAL);

    // Value writes
    //   A value write puts value at a place through the value door of the
    //   owner (foundation/core/Array.h, foundation/core/FixedHeapArray.h): one
    //   assignment with no body, so no code of the caller runs while it
    //   writes.  The element copies by its bytes, and the rule of the value
    //   reads holds for the borrow that value holds.

    // The element at position of a HeapArray becomes value.  A position at or
    // past size() ends the process.  Complexity: one compare and one
    // assignment.
    CRUCIBLE_INLINE constexpr void write(std::size_t position, T value) & noexcept
        requires HoldsHeapArray<Owner> && PlainPayload<T>
    {
        owner_.set(position, static_cast<T&&>(value));
    }

    // The element at a proven index of a FixedArray or of a FixedHeapArray
    // becomes value.  Complexity: one assignment.
    CRUCIBLE_INLINE constexpr void write(index_type_ index, T value) & noexcept
        requires HoldsFixedRun<Owner> && PlainPayload<T>
    {
        owner_.set(index, static_cast<T&&>(value));
    }

    // The element at key & (count - 1) of a MaskedArray becomes value.  An
    // empty holder ends the process.  Complexity: one assignment.
    CRUCIBLE_INLINE constexpr void write_masked(std::uint64_t key, T value) & noexcept
        requires HoldsMaskedArray<Owner> && PlainPayload<T>
    {
        owner_.set_masked(key, static_cast<T&&>(value));
    }

    // An element that does not copy by its bytes binds to these overloads, so
    // the refusal gives its reason.
    void write(std::size_t position, T value) & noexcept
        requires HoldsHeapArray<Owner> && (!PlainPayload<T>)
    = delete(CRUCIBLE_HOLDER_COPY_REFUSAL);
    void write(index_type_ index, T value) & noexcept
        requires HoldsFixedRun<Owner> && (!PlainPayload<T>)
    = delete(CRUCIBLE_HOLDER_COPY_REFUSAL);
    void write_masked(std::uint64_t key, T value) & noexcept
        requires HoldsMaskedArray<Owner> && (!PlainPayload<T>)
    = delete(CRUCIBLE_HOLDER_COPY_REFUSAL);

    // The read door of each kind: body gets the View of the const elements for
    // the time of the call, and the door gives the result of body, which holds
    // no borrow.  The gate of each door of the holder refuses a body that
    // reaches the holder, so the body reads nothing else of it.  The body
    // keeps no View past the call: it stores no borrow outside the door, and
    // its result holds none.  Complexity: O(1), and the cost of body.
    template <class Body>
        requires KeyedViewBody<Body, T, key_brand, run_type_> && ReachesNoErasedObject<Body>
    CRUCIBLE_INLINE constexpr auto with_view(Body&& body) const& noexcept {
        return static_cast<Body&&>(body)(owner_.view());
    }
    // The erasure twin.  Its constraint names the body concept of the door, so
    // it is more constrained than the twin of the result below.
    template <class Body>
        requires KeyedViewBody<Body, T, key_brand, run_type_> && (!ReachesNoErasedObject<Body>)
    void with_view(Body&& body) const& = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Body>
        requires std::is_nothrow_invocable_v<Body&&, run_type_> && (!ReachesNoLoanKey<Body, key_brand>)
    void with_view(Body&& body) const& = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class Body>
        requires LinearBody<Body> && std::is_invocable_v<Body&&, run_type_> && ReachesNoLoanKey<Body, key_brand>
    void with_view(Body&& body) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires StoringBody<Body> && std::is_invocable_v<Body&&, run_type_> && ReachesNoLoanKey<Body, key_brand>
    void with_view(Body&& body) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
        requires KeyedFrameGates<Body, T, key_brand>
    void with_view(Body&& body) const& = delete(
        "the body of the read door of a keyed holder takes the View of the const elements and throws nothing, and "
        "its result leaves the door, so it holds no reference and no address: give a plain value");
    template <class Body>
    void with_view(Body&& body) && = delete("a read door of a temporary keyed holder lends elements that the full "
                                            "expression ends");
    template <class Body>
    void with_view(Body&& body) const&& = delete("a read door of a temporary keyed holder lends elements that the "
                                                 "full expression ends");

    // Each proven index of a FixedArray or of a FixedHeapArray, in order:
    // `for (Index<N> index : holder.indices())`.  The range holds no borrow.
    [[nodiscard]] static constexpr auto indices() noexcept
        requires HoldsFixedRun<Owner>
    {
        return IndexRange<extent_>{};
    }

    // The View of the const elements, as the owner gives it.  It borrows this
    // holder.
    [[nodiscard]] constexpr auto view() const& noexcept { return owner_.view(); }
    void view() && = delete("a view of a temporary keyed holder points into storage that the full expression ends");
    void
    view() const&& = delete("a view of a temporary keyed holder points into storage that the full expression ends");

    // The const element at key & (count - 1) of a MaskedArray, as at_masked
    // of the array gives it.  Complexity: O(1).
    [[nodiscard]] constexpr T const& at_masked(std::uint64_t key) const& noexcept
        requires HoldsMaskedArray<Owner>
    {
        return owner_.at_masked(key);
    }
    void at_masked(std::uint64_t) && = delete("an element of a temporary keyed holder dangles at the end of the full "
                                              "expression");
    void at_masked(std::uint64_t) const&& = delete("an element of a temporary keyed holder dangles at the end of the "
                                                   "full expression");

    // The element at position of a HeapArray, for a read, as an Option of a
    // Ref with the fresh brand of the call, or no value at or past the count:
    // the body of get of the held HeapArray, one compare.  The read takes no
    // View, so its code is the code of get of a HeapArray.  The pack refuses
    // each explicit argument, and the result type holds the brand in
    // undeducible_brand_t.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires HoldsHeapArray<Owner> && NamesNoArgument<Refused...>
    [[nodiscard]] constexpr Option<Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>>
    get(std::size_t position) const& noexcept {
        return owner_.template element_of_<Fresh>(position);
    }
    void get(std::size_t) && = delete("an element of a temporary keyed holder dangles at the end of the full "
                                      "expression");
    void get(std::size_t) const&& = delete("an element of a temporary keyed holder dangles at the end of the full "
                                           "expression");

    // The loop `for (T const& element : holder)` of a HeapArray.
    [[nodiscard]] constexpr ViewCursor<T const> begin() const& noexcept
        requires HoldsHeapArray<Owner>
    {
        return owner_.begin();
    }
    [[nodiscard]] constexpr ViewCursor<T const> end() const& noexcept
        requires HoldsHeapArray<Owner>
    {
        return owner_.end();
    }
    void begin() && = delete("a cursor of a temporary keyed holder points into storage that the full expression ends");
    void end() && = delete("a cursor of a temporary keyed holder points into storage that the full expression ends");
    void
    begin() const&& = delete("a cursor of a temporary keyed holder points into storage that the full expression ends");
    void
    end() const&& = delete("a cursor of a temporary keyed holder points into storage that the full expression ends");

    // The const element at a proven index of a FixedArray or of a
    // FixedHeapArray.
    [[nodiscard]] constexpr T const& at(index_type_ index) const& noexcept
        requires HoldsFixedRun<Owner>
    {
        return owner_.at(index);
    }
    void at(index_type_) && = delete("an element of a temporary keyed holder dangles at the end of the full "
                                     "expression");
    void at(index_type_) const&& = delete("an element of a temporary keyed holder dangles at the end of the full "
                                          "expression");

    // The element door of a MaskedArray: body gets the element at
    // key & (count - 1) in place, as T&, for the time of the call, and the
    // door gives the result of body.  The private slot door of the array runs
    // the body.  The door always inlines, because it runs in the loops of
    // each op.  An empty holder ends the process, as at_masked does.
    // Complexity: O(1), and the cost of body.
    template <class Body>
        requires HoldsMaskedArray<Owner> && KeyedElementBody<Body, T, key_brand> && ReachesNoErasedObject<Body>
    CRUCIBLE_INLINE constexpr auto with_masked(std::uint64_t key, Body&& body) & noexcept {
        return owner_.lend_masked_slot_(key, static_cast<Body&&>(body));
    }
    // The erasure twin: its constraint is the gate of the door and the
    // negation of the erasure atom, so it binds only to a body that the other
    // gates admit.
    template <class Body>
        requires HoldsMaskedArray<Owner> && KeyedElementBody<Body, T, key_brand> && (!ReachesNoErasedObject<Body>)
    void with_masked(std::uint64_t key, Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Body>
        requires HoldsMaskedArray<Owner> && std::is_nothrow_invocable_v<Body&&, T&>
                  && (!ReachesNoLoanKey<Body, key_brand>)
    void with_masked(std::uint64_t key, Body&& body) & = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class Body>
        requires HoldsMaskedArray<Owner> && KeyedLinearElementBody<Body, T, key_brand>
    void with_masked(std::uint64_t key, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // The element door of a HeapArray: on_some gets the element at position
    // in place, as T&, for the time of the call, and at or past size() on_none
    // runs.  The private slot door of the array runs the arms.  The door
    // always inlines, because it runs in the loops of each op.  Complexity:
    // one compare, and the cost of the arm.
    template <class OnSome, class OnNone>
        requires HoldsHeapArray<Owner> && KeyedElementArms<OnSome, OnNone, T, key_brand>
              && ReachesNoErasedObject<OnSome> && ReachesNoErasedObject<OnNone>
    CRUCIBLE_INLINE constexpr auto with_element(std::size_t position, OnSome&& on_some, OnNone&& on_none) & noexcept {
        return owner_.lend_slot_(position, static_cast<OnSome&&>(on_some), static_cast<OnNone&&>(on_none));
    }
    template <class OnSome, class OnNone>
        requires HoldsHeapArray<Owner> && KeyedElementArms<OnSome, OnNone, T, key_brand>
                  && (!ReachesNoErasedObject<OnSome> || !ReachesNoErasedObject<OnNone>)
    void with_element(std::size_t position, OnSome&& on_some,
                      OnNone&& on_none) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class OnSome, class OnNone>
        requires HoldsHeapArray<Owner> && std::is_nothrow_invocable_v<OnSome&&, T&>
                  && std::is_nothrow_invocable_v<OnNone&&>
                  && (!ReachesNoLoanKey<OnSome, key_brand> || !ReachesNoLoanKey<OnNone, key_brand>)
    void with_element(std::size_t position, OnSome&& on_some,
                      OnNone&& on_none) & = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class OnSome, class OnNone>
        requires HoldsHeapArray<Owner> && std::is_invocable_v<OnSome&&, T&>
                  && (!::foundation::linear::HoldsNoLinearValue<OnSome>
                      || !::foundation::linear::HoldsNoLinearValue<OnNone>)
    void with_element(std::size_t position, OnSome&& on_some,
                      OnNone&& on_none) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // The element door of a FixedArray or of a FixedHeapArray: body gets the
    // element at a proven index in place, as T&, and the door gives the result
    // of body.  The door reads the run of the array that it holds with the key
    // of a frame, so the kind stale-borrow reads the lend as a borrow of this
    // holder.  Complexity: O(1), and the cost of body.
    template <class Body>
        requires HoldsFixedRun<Owner> && KeyedElementBody<Body, T, key_brand> && ReachesNoErasedObject<Body>
    CRUCIBLE_INLINE constexpr auto with_element(index_type_ index, Body&& body) & noexcept {
        return static_cast<Body&&>(body)(frame_run_(KeyedMintFrameKeyDoor::key_(), owner_).at(index));
    }
    template <class Body>
        requires HoldsFixedRun<Owner> && KeyedElementBody<Body, T, key_brand> && (!ReachesNoErasedObject<Body>)
    void with_element(index_type_ index, Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Body>
        requires HoldsFixedRun<Owner> && std::is_nothrow_invocable_v<Body&&, T&> && (!ReachesNoLoanKey<Body, key_brand>)
    void with_element(index_type_ index, Body&& body) & = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class Body>
        requires HoldsFixedRun<Owner> && KeyedLinearElementBody<Body, T, key_brand>
    void with_element(index_type_ index, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // The frame door of a FixedArray or of a FixedHeapArray: body gets the
    // ViewMut<T, Fresh, N> of the elements in place, with the scope brand of
    // the frame, and the door gives the result of body.  The array stays in
    // place, and the door writes no byte of it.  The pack refuses each
    // explicit argument, so no caller names the brand.  Complexity: O(1), and
    // the cost of body.
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires HoldsFixedRun<Owner> && NamesNoArgument<Refused...>
              && KeyedFrameBody<Body, T, key_brand, Fresh, extent_> && ReachesNoErasedObject<Body>
    constexpr auto with_mut(Body&& body) & noexcept {
        return static_cast<Body&&>(body)(ViewMut<T, Fresh, extent_>{KeyedMintFrameKeyDoor::key_(),
                                                                    frame_run_(KeyedMintFrameKeyDoor::key_(), owner_)});
    }
    // The erasure twin.  Its constraint names each concept of the twin of the
    // frame body below, so it is the more constrained one, and a body that
    // only the erasure atom refuses binds to it.
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires HoldsFixedRun<Owner> && NamesNoArgument<Refused...>
                  && KeyedFrameBody<Body, T, key_brand, Fresh, extent_> && (!ReachesNoErasedObject<Body>)
    void with_mut(Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires HoldsFixedRun<Owner> && NamesNoArgument<Refused...>
                  && KeyReachingFrameBody<Body, T, key_brand, Fresh, extent_>
    void with_mut(Body&& body) & = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires HoldsFixedRun<Owner> && NamesNoArgument<Refused...>
                  && KeyedLinearFrameBody<Body, T, key_brand, Fresh, extent_>
    void with_mut(Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires HoldsFixedRun<Owner> && NamesNoArgument<Refused...> && KeyedFrameGates<Body, T, key_brand>
    void with_mut(Body&& body) & = delete(CRUCIBLE_FRAME_BODY_REFUSAL);
    template <class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires HoldsFixedRun<Owner> && NamesNoArgument<Refused...>
                  && KeyedStoringFrameBody<Body, T, key_brand, Fresh, extent_>
    void with_mut(Body&& body) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
        requires HoldsFixedRun<Owner>
    void with_mut(Body&& body) const& = delete("a const keyed holder lends no writer of its elements: read them "
                                               "through view()");
    template <class Body>
        requires HoldsFixedRun<Owner>
    void with_mut(Body&& body) && = delete("a frame door of a temporary keyed holder lends elements that the full "
                                           "expression ends");
    template <class Body>
        requires HoldsFixedRun<Owner>
    void with_mut(Body&& body) const&& = delete("a frame door of a temporary keyed holder lends elements that the "
                                                "full expression ends");

    // Each element of a heap array becomes value.  The door moves the array
    // into the frame door of a heap array (foundation/core/Array.h) and back,
    // so the holder holds no storage while an assignment of an element runs.
    // No body of a door of this holder reaches the holder, so no reference
    // into the storage lives while the door writes.  Complexity: O(size()).
    void fill(T const& value) & noexcept
        requires(HoldsHeapArray<Owner> || HoldsMaskedArray<Owner>) && std::is_nothrow_copy_assignable_v<T>
    {
        owner_ = ::foundation::core::with_mut(static_cast<Owner&&>(owner_), [&value](auto run) noexcept {
            for (T& element : run) {
                element = value;
            }
        });
    }

    // The holder takes the storage of fresh, and then the elements that it
    // held end, so fresh can live in one of them.  Complexity: O(1), and the
    // end of the old elements.
    void replace(Owner&& fresh) & noexcept
        requires HoldsHeapArray<Owner> || HoldsMaskedArray<Owner>
    {
        owner_ = static_cast<Owner&&>(fresh);
    }

    // The heap array of the holder, which is empty after the call.  The
    // holder keeps its key, so replace gives it storage again.  Complexity:
    // O(1).
    [[nodiscard]] Owner take() & noexcept
        requires HoldsHeapArray<Owner> || HoldsMaskedArray<Owner>
    {
        return static_cast<Owner&&>(owner_);
    }
};

// A holder of the fresh brand of the call site, for a local of a function:
//   auto holder = mint_keyed(fixed_array_owner<int, 64>);
// The maker builds the owner with no key from the arguments, and the holder
// holds it beside its one key.  The holder comes back as a prvalue, so it is
// the object that the call initializes, and nothing moves.  The brand is the
// fresh brand of the call site (CRUCIBLE_FRESH_BRAND), in undeducible_brand_t,
// so no caller names it, and the pack refuses each explicit argument.
//
// One mint call gives one brand for each instance of the function that holds
// it.  A call that depends on no template parameter gives one brand to each
// instance of a function template, and a call that depends on a parameter
// gives each instance a brand of its own.  Two holders of one class refuse
// each other: the gate of each door refuses a body that reaches either of them
// (the key brand).  Two holders of two classes can open each other, and never
// a holder whose frame is open, because the body of that frame cannot reach
// it.  Complexity: the cost of the maker.
template <class... Refused, class Make, class... Arguments, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
    requires(sizeof...(Refused) == 0) && HeldOwnerMake<Make, Arguments...>
[[nodiscard]] constexpr Keyed<held_owner_t<Make, Arguments...>, ::foundation::brand::undeducible_brand_t<Fresh>>
mint_keyed(Make const& make, Arguments&&... arguments) noexcept {
    return Keyed<held_owner_t<Make, Arguments...>, Fresh>{make, static_cast<Arguments&&>(arguments)...};
}

// A maker that holds a linear value by value binds to this overload, so the
// refusal gives its reason.
template <class... Refused, class Make, class... Arguments>
    requires(!::foundation::linear::HoldsNoLinearValue<Make>)
void mint_keyed(Make const& make, Arguments&&... arguments) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

}  // namespace foundation::core
