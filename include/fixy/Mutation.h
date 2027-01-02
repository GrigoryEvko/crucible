#pragma once

#include <fixy/GradedFacade.h>
#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/Graded.h>
#include <foundation/algebra/GradedTrait.h>
#include <foundation/algebra/lattices/MonotoneLattice.h>
#include <foundation/algebra/lattices/SeqPrefixLattice.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Index.h>
#include <foundation/core/Number.h>
#include <foundation/core/Oracle.h>
#include <foundation/core/Order.h>
#include <foundation/core/Ref.h>
#include <foundation/core/SegmentList.h>
#include <foundation/reflect/Instance.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>

namespace fixy {

template <typename T>
class WriteOnce;
template <typename Ptr>
class WriteOnceNonNull;

}  // namespace fixy

namespace foundation::core {

// The door of the two write-once slots to the door of a Ref (the doors of the
// owners above foundation/core/Ref.h).  Its one member is private, and
// WriteOnce and WriteOnceNonNull are its friends.  The invariant: a slot lends
// its value only after the test that a set filled it, or in the set that
// fills it, the value lives as long as the slot, and the brand is the fresh
// brand of the call or the brand of the Ref that the set took.  A home owner
// row of utils/rule-table.txt keeps this definition in this header.
class WriteOnceRefDoor final : ::foundation::NoObject<WriteOnceRefDoor> {
    template <typename T>
    friend class ::fixy::WriteOnce;
    template <typename Ptr>
    friend class ::fixy::WriteOnceNonNull;

    // The value of a filled slot, as a Ref of the brand.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

}  // namespace foundation::core

namespace fixy {

// The type of an AtomicMonotonic names the writer of the counter (the writer
// of a counter, at AtomicMonotonic).  void names a counter that each thread
// can advance.  A SoleWriterProof<Owner, Role> names a counter of one writer.
//
// Monotonic names AtomicMonotonic as a friend, for the checked publish that
// steps the copy of the counter (advance_sole_writer_from with a copy).
template <typename T, typename Writer = void, typename Cmp = ::foundation::core::Ascending>
    requires std::is_trivially_copyable_v<T>
class AtomicMonotonic;

// The claims the carriers below make that no lattice grades.  Each is a
// declared-only identity that foundation/diag/RowHash.h folds, so a
// carrier here takes a cache slot of its own rather than the zero every
// bare payload shares.  AppendOnly and Monotonic grade on a lattice and
// need none.
namespace row_discipline {
template <typename KeyFn, typename Cmp>
struct ordered_append_only;
template <auto Max>
struct bounded_monotonic;
template <std::uint64_t MaxStep>
struct wide_monotonic;
struct write_once;
struct write_once_non_null;
template <typename Cmp>
struct atomic_monotonic;
}  // namespace row_discipline

// Both traits are the one reflection query of foundation/reflect/Instance.h
// asked of a different template.  The struct forms stay, because callers
// read `::value` off them.  Struct and value are each derived from the
// concept, so neither is a door: a specialization of one changes what
// its own readers see and nothing the concept answers.
template <typename T>
struct is_writeonce : std::bool_constant<::foundation::reflect::IsInstanceOf<T, ^^WriteOnce>> {};
template <typename T>
inline constexpr bool is_writeonce_v = ::foundation::reflect::IsInstanceOf<T, ^^WriteOnce>;

template <typename T>
struct is_writeoncenonnull : std::bool_constant<::foundation::reflect::IsInstanceOf<T, ^^WriteOnceNonNull>> {};
template <typename T>
inline constexpr bool is_writeoncenonnull_v = ::foundation::reflect::IsInstanceOf<T, ^^WriteOnceNonNull>;

// Every constructor below is private.  The mint_* function declared
// beside each class is its one door, and the concept on that door
// names what the class asks of its type arguments.

// Append-only logs
//   AppendOnly<T>         the elements in the order of their appends
//   OrderedAppendOnly<T>  the same, with a key that never goes down
// A log keeps its elements in a SegmentList of foundation/core/SegmentList.h,
// and it shows no door that removes, moves out or writes an element.
//
//   append(alloc, item)   puts item after the last element.  The allocation
//                         capability comes first, so each allocation shows at
//                         its call.  A log has no maximum, and an exhausted
//                         memory ends the process in the allocation door of
//                         foundation/core/Heap.h.  So append gives nothing, and
//                         it does not throw
//   append_with(alloc, make)
//                         builds the element from make(position) in place, so a
//                         pinned element passes.  An ordered log has none,
//                         because it reads the key of an item before the item
//                         goes into the log
//   log[i], front(), back()
//                         the const element.  A read at or past size() ends the
//                         process
//   peek()                the SegmentList, for each other read: get and last,
//                         the loop, walk() and segments()
//   std::move(log).drain()
//                         gives the SegmentList, and ends the log
//
// No append moves an element, so a reference to an element, and a View of a
// segment, stay correct across each append, until the log ends.  A log gives no
// View of all its elements, because they are in segments.  segments() gives the
// View of each run, and walk() gives each element.

// The element of a log: an element that an owner holds.  No append moves an
// element of the log, so the element can be a pinned object.
template <typename T>
concept AppendOnlyElement = ::foundation::core::OwnedElement<T>;

// The element of an ordered log.  The log reads the key of an item before the
// item moves into it, so the item moves.
template <typename T>
concept OrderedLogElement = AppendOnlyElement<T> && ::foundation::core::MovedSegmentElement<T>;

// The reason of the deleted twins of the reads of a log.
#define CRUCIBLE_LOG_TEMPORARY_REFUSAL \
    "an element of a temporary log dangles at the end of the full expression: read a log that has a name"

// Cmp is an order of the carrier that states its laws (OrderOf of
// foundation/core/Order.h), and the carrier moves into and out of the lattice.
template <typename T, typename Cmp>
concept MonotoneCarrier = std::move_constructible<T> && ::foundation::core::OrderOf<Cmp, T>;

// The two orders whose direction a step of one can read.  Ascending moves a
// cell up, and Descending moves it down.  The bump of each monotone cell steps
// in that direction, and a cell over another order has no bump.
template <typename Cmp>
concept AscendingOrder = std::same_as<Cmp, ::foundation::core::Ascending>;

template <typename Cmp>
concept DescendingOrder = std::same_as<Cmp, ::foundation::core::Descending>;

// The integer types that std::cmp_less and std::in_range accept: every
// integral type except bool and the character types.
template <typename T>
concept ComparableInteger =
    std::integral<T> && !std::same_as<std::remove_cv_t<T>, bool> && !std::same_as<std::remove_cv_t<T>, char>
    && !std::same_as<std::remove_cv_t<T>, wchar_t> && !std::same_as<std::remove_cv_t<T>, char8_t>
    && !std::same_as<std::remove_cv_t<T>, char16_t> && !std::same_as<std::remove_cv_t<T>, char32_t>;

// The carrier and the bound are integers, and the carrier holds the
// bound exactly.  A conversion to a carrier that cannot hold the bound
// changes it: 300 becomes 44 in a uint8_t, and -1 becomes the maximum
// of a uint32_t.  Every comparison against the bound is a std::cmp_*
// call, so a signed bound and an unsigned carrier compare by value.
template <typename T, auto Max, typename Cmp>
concept BoundedMonotoneCarrier =
    MonotoneCarrier<T, Cmp> && ComparableInteger<T> && ComparableInteger<decltype(Max)> && (std::in_range<T>(Max));

// The nullptr sentinel exists only for a pointer.  The slot takes and gives
// a Ref of its pointee, so the pointee is an object type: a foreign handle
// uses a declared opaque class, not void.
template <typename Ptr>
concept SlotPointer = std::is_pointer_v<Ptr> && std::is_object_v<std::remove_pointer_t<Ptr>>;

template <typename T>
class AppendOnly;

// The one door of an AppendOnly: an empty log.  It allocates nothing.
template <typename T>
    requires AppendOnlyElement<T>
[[nodiscard]] constexpr AppendOnly<T> mint_append_only() noexcept;

template <typename T>
class [[nodiscard]] AppendOnly
    : public graded_facade<::foundation::algebra::ModalityKind::Absolute,
                           ::foundation::algebra::lattices::SeqPrefixLattice<T>,
                           ::foundation::core::SegmentList<T, ::foundation::core::HandedOn>> {
    static_assert(!is_writeonce_v<T>, "AppendOnly<WriteOnce<T>> is redundant: AppendOnly already guarantees "
                                      "that emplaced elements are never mutated, reassigned, or removed. "
                                      "Use AppendOnly<T> directly — the WriteOnce layer adds no invariant "
                                      "and doubles per-element storage by one std::optional tag byte.");
    static_assert(!is_writeoncenonnull_v<T>,
                  "[AppendOnly_Over_WriteOnceNonNull_Redundant] AppendOnly<WriteOnceNonNull<T*>> "
                  "is redundant: AppendOnly already guarantees that emplaced elements "
                  "are never mutated, reassigned, or removed, which subsumes "
                  "WriteOnceNonNull's single-set guarantee.  Use AppendOnly<T*> directly "
                  "when the elements are pointers, and rely on a per-insertion "
                  "non-null contract at the call site if that is the real invariant. "
                  "(symmetric with the AppendOnly<WriteOnce<T>> rejection above)");

public:
    // The one wrapper whose value_type is not the substrate's: it wraps
    // a container and grades the container, while what it holds is the
    // element.  Declaring value_type here hides the base's, and the
    // member below is what tells GradedWrapper to admit the mismatch.
    // It is a member, because a class body cannot be reopened from
    // another translation unit the way a trait can be specialized from
    // one.
    // modality and the two name forwarders still arrive from
    // graded_facade.
    using value_type = T;
    static constexpr bool value_type_decoupled = true;
    // drain hands the segments of the log on to the caller.
    using storage_type = ::foundation::core::SegmentList<T, ::foundation::core::HandedOn>;

    using facade_ = graded_facade<::foundation::algebra::ModalityKind::Absolute,
                                  ::foundation::algebra::lattices::SeqPrefixLattice<T>, storage_type>;
    using typename facade_::graded_type;
    using typename facade_::lattice_type;

private:
    graded_type impl_;

    using key_ = ::foundation::algebra::grade_key<AppendOnly>;

    constexpr AppendOnly() noexcept : impl_{storage_type{}} {}

    template <typename U>
        requires AppendOnlyElement<U>
    friend constexpr AppendOnly<U> mint_append_only() noexcept;

public:
    // A copy would allocate, and no allocation capability shows at a copy.  An
    // assignment would drop every element the log holds.
    AppendOnly(AppendOnly const&) =
        delete("a copy of an AppendOnly allocates, and no allocation capability shows at a copy");
    constexpr AppendOnly(AppendOnly&&) noexcept = default;
    AppendOnly& operator=(AppendOnly const&) =
        delete("AppendOnly never removes an element. An assignment would drop every element it holds.");
    AppendOnly& operator=(AppendOnly&&) =
        delete("AppendOnly never removes an element. An assignment would drop every element it holds.");

    // The lattice grade is derived from the container size, so growing
    // the tail updates it with no separate field to maintain.  Growing is
    // the one write this class makes, which keeps the derived grade
    // moving up the order.
    template <class Marker>
        requires ::foundation::core::AllocationCapability<Marker> && ::foundation::core::MovedSegmentElement<T>
    void append(Marker allocation, T item) & noexcept {
        impl_.peek_mut(key_{}).append(allocation, std::move(item));
    }
    template <class Marker>
        requires ::foundation::core::AllocationCapability<Marker> && (!::foundation::core::MovedSegmentElement<T>)
    void append(Marker allocation, T const& item) & =
        delete("append moves the item into the log, and this element does not move: build it in place with "
               "append_with");

    // As append, or the refusal of the host of the storage of a new segment.  A
    // refused append changes nothing in the log, and item ends with the call.
    template <class Marker>
        requires ::foundation::core::AllocationCapability<Marker> && ::foundation::core::MovedSegmentElement<T>
              && ::foundation::core::DroppablePayload<T>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::alloc::AllocError>
    try_append(Marker allocation, T item) & noexcept {
        return impl_.peek_mut(key_{}).try_append(allocation, std::move(item));
    }

    // Builds the element from make(position) in the log, with no copy and no
    // move.
    template <class Marker, class Make>
        requires ::foundation::core::MakesSegmentElement<T, Marker, Make>
    [[= ::foundation::linear::borrow_match{}]] void append_with(Marker allocation, Make&& make) & noexcept {
        ::foundation::core::admit_arm(*this, make);
        ::foundation::linear::lend_kept(make);
        impl_.peek_mut(key_{}).append_with(allocation, static_cast<Make&&>(make));
    }

    // Builds the element from args, and then appends it.
    template <class Marker, typename... Args>
        requires ::foundation::core::AllocationCapability<Marker>
    void emplace(Marker allocation, Args&&... args) & noexcept(noexcept(T{std::forward<Args>(args)...})) {
        append(allocation, T{std::forward<Args>(args)...});
    }

    // Each read checks its index in each build and under each contract
    // semantic.  OrderedAppendOnly reads through these members, so it gets the
    // same checks.
    [[nodiscard]] T const& operator[](std::size_t i) const& noexcept {
        CRUCIBLE_FATAL_INVARIANT(i < size());
        return *impl_.peek().get(i).expect("the check above found the element");
    }
    [[nodiscard]] T const& front() const& noexcept {
        CRUCIBLE_FATAL_INVARIANT(!empty());
        return *impl_.peek().get(0).expect("the check above found an element");
    }
    [[nodiscard]] T const& back() const& noexcept {
        CRUCIBLE_FATAL_INVARIANT(!empty());
        return *impl_.peek().last().expect("the check above found an element");
    }
    void operator[](std::size_t i) const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);
    void front() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);
    void back() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);

    [[nodiscard]] std::size_t size() const noexcept { return impl_.peek().size(); }
    [[nodiscard]] bool empty() const noexcept { return size() == 0; }

    // The elements, for each read that this class does not name.  A const list
    // has no door that changes an element.
    [[nodiscard]] constexpr storage_type const& peek() const& noexcept { return impl_.peek(); }
    void peek() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);

    // Gives the elements to the caller, and leaves the log empty.
    [[nodiscard]] constexpr storage_type drain() && noexcept { return std::move(impl_).consume(); }

    // value_type_name reports the storage type, not the element type.
    // The graded value here is the container.
};

template <typename T>
    requires AppendOnlyElement<T>
[[nodiscard]] constexpr AppendOnly<T> mint_append_only() noexcept {
    return AppendOnly<T>{};
}

// KeyFn and Cmp must be empty and default-constructible, and the two
// static_asserts below reject anything else.
//
// The requirement is semantic before it is structural. append compares
// each item against the one already at the back and against nothing
// else, so the ordering claim of the whole sequence is the conjunction
// of those pairwise answers. That conjunction means "sorted" only while
// one fixed comparator gives every answer. A comparator carrying state
// can answer differently for the same pair at two different appends, and
// the accepted sequence is then ordered under no single comparator --
// the invariant the wrapper exists to hold stops being a property of the
// contents. The same argument applies to a projection that reads state:
// the key of an element would depend on when it was appended.
//
// Emptiness is also what the layout pin in the check file of this header
// relies on. Both
// members collapse into the AppendOnly through [[no_unique_address]]
// only while they have nothing to store.
//
// append reads the members, and it does not construct a fresh KeyFn{}
// and Cmp{} for each call. The two are equivalent for an empty functor.
// Reading the members keeps the code honest if the constraint is ever
// relaxed, because a stateful functor is then read and not ignored.

template <typename T, typename KeyFn = ::foundation::core::ByElement, typename Cmp = ::foundation::core::Ascending>
class OrderedAppendOnly;

// The one door of an OrderedAppendOnly: an empty log.  It allocates nothing.
template <typename T, typename KeyFn = ::foundation::core::ByElement, typename Cmp = ::foundation::core::Ascending>
    requires OrderedLogElement<T>
[[nodiscard]] constexpr OrderedAppendOnly<T, KeyFn, Cmp> mint_ordered_append_only() noexcept;

template <typename T, typename KeyFn, typename Cmp>
class [[nodiscard]] OrderedAppendOnly {
    static_assert(std::is_empty_v<KeyFn> && std::is_default_constructible_v<KeyFn>,
                  "OrderedAppendOnly: KeyFn must be empty and default-constructible. A projection that reads state "
                  "makes an element's key depend on when it was appended, so the stored order stops being a property "
                  "of the contents.");
    static_assert(
        ::foundation::core::OrderOf<Cmp, std::remove_cvref_t<::foundation::linear::lent_result_t<KeyFn, const T&>>>,
        "OrderedAppendOnly: Cmp is no order of the keys that states its laws (OrderOf of "
        "foundation/core/Order.h). append compares only against the back element, so a comparator that "
        "holds state or is no strict total order admits a sequence that is ordered under no comparator.");

    AppendOnly<T> inner_ = mint_append_only<T>();
    [[no_unique_address]] KeyFn key_{};
    [[no_unique_address]] Cmp cmp_{};

    constexpr OrderedAppendOnly() noexcept = default;

    template <typename U, typename K, typename C>
        requires OrderedLogElement<U>
    friend constexpr OrderedAppendOnly<U, K, C> mint_ordered_append_only() noexcept;

    // True when the log is empty, or the key of item is not less than the key of
    // the last element.
    [[nodiscard]] bool keeps_order_(T const& item) const noexcept {
        return inner_.empty() || !cmp_(key_(item), key_(inner_.back()));
    }

public:
    using value_type = T;
    using row_discipline = ::fixy::row_discipline::ordered_append_only<KeyFn, Cmp>;
    using row_payload = AppendOnly<T>;
    using key_type = ::foundation::linear::lent_result_t<KeyFn, const T&>;
    using key_fn_type = KeyFn;
    using comparator = Cmp;
    using storage_type = ::foundation::core::SegmentList<T, ::foundation::core::HandedOn>;

    static_assert(::foundation::linear::LentNothrowCall<KeyFn const&, T const&>
                      && ::foundation::linear::LentNothrowCall<Cmp const&, key_type, key_type>,
                  "OrderedAppendOnly: KeyFn and Cmp must not throw, and they hold no linear value by value. append "
                  "calls the two with no consume, and it does not throw.");

    OrderedAppendOnly(OrderedAppendOnly const&) =
        delete("a copy of an OrderedAppendOnly allocates, and no allocation capability shows at a copy");
    constexpr OrderedAppendOnly(OrderedAppendOnly&&) noexcept = default;
    OrderedAppendOnly& operator=(OrderedAppendOnly const&) =
        delete("OrderedAppendOnly never removes an element. An assignment would drop every element it holds.");
    OrderedAppendOnly& operator=(OrderedAppendOnly&&) =
        delete("OrderedAppendOnly never removes an element. An assignment would drop every element it holds.");

    // As the append of AppendOnly, and the key of item is not less than the key
    // of the last element.
    template <class Marker>
        requires ::foundation::core::AllocationCapability<Marker>
    void append(Marker allocation, T item) & noexcept {
        CRUCIBLE_PRE(keeps_order_(item));
        inner_.append(allocation, std::move(item));
    }

    // As append, or the refusal of the host, as the try_append of AppendOnly
    // gives it.
    template <class Marker>
        requires ::foundation::core::AllocationCapability<Marker> && ::foundation::core::DroppablePayload<T>
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::alloc::AllocError>
    try_append(Marker allocation, T item) & noexcept {
        CRUCIBLE_PRE(keeps_order_(item));
        return inner_.try_append(allocation, std::move(item));
    }

    // The key of an element cannot be projected before the element
    // exists, so emplace builds the element first and then checks it.
    template <class Marker, typename... Args>
        requires ::foundation::core::AllocationCapability<Marker>
    void emplace(Marker allocation, Args&&... args) & noexcept(noexcept(T{std::forward<Args>(args)...})) {
        append(allocation, T{std::forward<Args>(args)...});
    }

    // The reads are those of AppendOnly.
    [[nodiscard]] T const& operator[](std::size_t i) const& noexcept { return inner_[i]; }
    [[nodiscard]] T const& front() const& noexcept { return inner_.front(); }
    [[nodiscard]] T const& back() const& noexcept { return inner_.back(); }
    void operator[](std::size_t i) const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);
    void front() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);
    void back() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);

    [[nodiscard]] std::size_t size() const noexcept { return inner_.size(); }
    [[nodiscard]] bool empty() const noexcept { return inner_.empty(); }

    [[nodiscard]] constexpr storage_type const& peek() const& noexcept { return inner_.peek(); }
    void peek() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);

    [[nodiscard]] constexpr storage_type drain() && noexcept { return std::move(inner_).drain(); }
};

template <typename T, typename KeyFn, typename Cmp>
    requires OrderedLogElement<T>
[[nodiscard]] constexpr OrderedAppendOnly<T, KeyFn, Cmp> mint_ordered_append_only() noexcept {
    return OrderedAppendOnly<T, KeyFn, Cmp>{};
}

// The limits of a WideMonotonic (the wide counter below): its start is below
// 2^62, and its bound of one step is at most 2^32.
inline constexpr std::uint64_t wide_start_limit = std::uint64_t{1} << 62;
inline constexpr std::uint64_t wide_step_limit = std::uint64_t{1} << 32;

// The bound of one step of a WideMonotonic: at least one, so that each step
// moves the count, and at most wide_step_limit.
template <std::uint64_t MaxStep>
concept WideStepBound = MaxStep >= 1 && MaxStep <= wide_step_limit;

// Monotonic names WideMonotonic as a friend, for the step that its type
// proves.
template <std::uint64_t MaxStep>
    requires WideStepBound<MaxStep>
class WideMonotonic;

// Cmp fixes the direction of travel. With the default Ascending,
// advance accepts a value that is not less than the current one.
// Descending gives decreasing-only semantics.

template <typename T, typename Cmp = ::foundation::core::Ascending>
class Monotonic;

template <typename T, typename Cmp = ::foundation::core::Ascending>
    requires MonotoneCarrier<T, Cmp>
[[nodiscard]] constexpr Monotonic<T, Cmp> mint_monotonic(T initial) noexcept(std::is_nothrow_move_constructible_v<T>);

template <typename T, typename Cmp>
class [[nodiscard]] Monotonic : public graded_facade<::foundation::algebra::ModalityKind::Absolute,
                                                     ::foundation::algebra::lattices::MonotoneLattice<T, Cmp>, T> {
public:
    using comparator_type = Cmp;

    // value_type, modality and the two name forwarders arrive from
    // graded_facade.  The base is dependent, so the two names this
    // class body uses unqualified are re-declared here rather than
    // found by lookup.
    using facade_ = graded_facade<::foundation::algebra::ModalityKind::Absolute,
                                  ::foundation::algebra::lattices::MonotoneLattice<T, Cmp>, T>;
    using typename facade_::graded_type;
    using typename facade_::lattice_type;

private:
    graded_type impl_;

    constexpr explicit Monotonic(T initial) noexcept(std::is_nothrow_move_constructible_v<T>)
        : impl_{std::move(initial)} {}

    template <typename U, typename C>
        requires MonotoneCarrier<U, C>
    friend constexpr Monotonic<U, C> mint_monotonic(U initial) noexcept(std::is_nothrow_move_constructible_v<U>);

    template <typename U, typename W, typename C>
        requires std::is_trivially_copyable_v<U>
    friend class AtomicMonotonic;

    // A WideMonotonic writes the value of its step with no order check.
    template <std::uint64_t MaxStep>
        requires WideStepBound<MaxStep>
    friend class WideMonotonic;

    // The step of a copy of a counter after the checked publish of
    // AtomicMonotonic proved that the copy holds current.  The order check
    // compares two values in registers, so it reads the value of the copy no
    // second time after the store of the counter.
    CRUCIBLE_INLINE constexpr void
    advance_from_checked_(T current, T new_value) noexcept(std::is_nothrow_move_constructible_v<T>) {
        CRUCIBLE_PRE(lattice_type::leq(current, new_value));
        impl_ = graded_type{std::move(new_value)};
    }

public:
    // An assignment writes any value over the current one, so it would
    // move the counter backward.  reset_under_quiescence is the one
    // backward step, and it says so at the call site.
    constexpr Monotonic(Monotonic const&) = default;
    constexpr Monotonic(Monotonic&&) = default;
    Monotonic& operator=(Monotonic const&) = delete(
        "Monotonic only advances. An assignment would move it backward. Use advance, or use reset_under_quiescence to "
        "go back.");
    Monotonic& operator=(Monotonic&&) = delete(
        "Monotonic only advances. An assignment would move it backward. Use advance, or use reset_under_quiescence to "
        "go back.");

    [[nodiscard]] constexpr const T& get() const noexcept { return impl_.peek(); }
    [[nodiscard]] constexpr const T& current() const noexcept { return impl_.peek(); }

    // lattice_type::leq(current, new_value) is exactly
    // !Cmp{}(new_value, current): the new value does not go backward.  Each
    // step of a counter is one compare and one store, so it is always inline,
    // and the text of a failed precondition stands in the cold part.
    CRUCIBLE_INLINE constexpr void advance(T new_value) noexcept(std::is_nothrow_move_constructible_v<T>) {
        CRUCIBLE_PRE(lattice_type::leq(impl_.peek(), new_value));
        impl_ = graded_type{std::move(new_value)};
    }

    CRUCIBLE_INLINE constexpr bool try_advance(T new_value) noexcept(std::is_nothrow_move_constructible_v<T>) {
        if (!lattice_type::leq(impl_.peek(), new_value)) return false;
        impl_ = graded_type{std::move(new_value)};
        return true;
    }

    // A step of one in the direction of Cmp: Ascending adds one, and
    // Descending takes one away.  A step past the end of T would wrap the
    // value to the other end, so the precondition refuses a value at the end
    // of T.  The step goes from the value that the precondition read, so the
    // order check of the step compares two registers, and the optimizer
    // folds it into the precondition.
    CRUCIBLE_INLINE constexpr void bump() noexcept
        requires ::foundation::core::Integer<T> && (AscendingOrder<Cmp> || DescendingOrder<Cmp>)
    {
        T const prior = impl_.peek();
        CRUCIBLE_PRE(prior != (AscendingOrder<Cmp> ? ::foundation::core::max_of<T> : ::foundation::core::min_of<T>));
        T const stepped = AscendingOrder<Cmp> ? static_cast<T>(prior + T{1}) : static_cast<T>(prior - T{1});
        advance_from_checked_(prior, stepped);
    }

    // The only way to move the value backward. The caller must ensure
    // nothing else observes or advances it across this call. The type
    // system cannot prove quiescence.
    constexpr void reset_under_quiescence(T value = T{}) noexcept(std::is_nothrow_move_constructible_v<T>) {
        impl_ = graded_type{std::move(value)};
    }
};

template <typename T, typename Cmp>
    requires MonotoneCarrier<T, Cmp>
[[nodiscard]] constexpr Monotonic<T, Cmp> mint_monotonic(T initial) noexcept(std::is_nothrow_move_constructible_v<T>) {
    return Monotonic<T, Cmp>{std::move(initial)};
}

// This is not Refined<bounded_above<Max>, Monotonic<T>> because Refined
// checks its predicate once at construction, so every later advance on
// the inner Monotonic escapes the bound and the alias fails silently.
// Nesting a Monotonic and re-applying the bound at each mutation site
// is the form that holds.

template <typename T, auto Max, typename Cmp = ::foundation::core::Ascending>
class BoundedMonotonic;

template <typename T, auto Max, typename Cmp = ::foundation::core::Ascending>
    requires BoundedMonotoneCarrier<T, Max, Cmp>
[[nodiscard]] constexpr BoundedMonotonic<T, Max, Cmp>
mint_bounded_monotonic(T initial) noexcept(std::is_nothrow_move_constructible_v<T>);

template <typename T, auto Max, typename Cmp>
class [[nodiscard]] BoundedMonotonic {
    Monotonic<T, Cmp> inner_;
    // No byte route builds a counter, so no counter holds a value above
    // its bound.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    // Exact: the door's concept proved that T holds the bound.
    static constexpr T kMax = static_cast<T>(Max);

    // The bound is checked before the member takes the value, as a
    // precondition of the constructor.
    [[nodiscard]] static constexpr T within_bound_(T initial) noexcept(std::is_nothrow_move_constructible_v<T>) {
        CRUCIBLE_PRE(std::cmp_less_equal(initial, Max));
        return initial;
    }

    constexpr explicit BoundedMonotonic(T initial) noexcept(std::is_nothrow_move_constructible_v<T>)
        : inner_{mint_monotonic<T, Cmp>(within_bound_(std::move(initial)))} {}

    template <typename U, auto M, typename C>
        requires BoundedMonotoneCarrier<U, M, C>
    friend constexpr BoundedMonotonic<U, M, C>
    mint_bounded_monotonic(U initial) noexcept(std::is_nothrow_move_constructible_v<U>);

public:
    using value_type = T;
    using comparator_type = Cmp;
    using row_discipline = ::fixy::row_discipline::bounded_monotonic<Max>;
    using row_payload = Monotonic<T, Cmp>;
    static constexpr T max() noexcept { return kMax; }

    constexpr BoundedMonotonic(BoundedMonotonic const&) = default;
    constexpr BoundedMonotonic(BoundedMonotonic&&) = default;
    BoundedMonotonic& operator=(BoundedMonotonic const&) =
        delete("BoundedMonotonic only advances. An assignment would move it backward.");
    BoundedMonotonic&
    operator=(BoundedMonotonic&&) = delete("BoundedMonotonic only advances. An assignment would move it backward.");

    [[nodiscard]] constexpr const T& get() const noexcept { return inner_.get(); }
    [[nodiscard]] constexpr const T& current() const noexcept { return inner_.current(); }

    constexpr void advance(T new_value) noexcept(std::is_nothrow_move_assignable_v<T>) {
        CRUCIBLE_PRE(std::cmp_less_equal(new_value, Max));
        inner_.advance(std::move(new_value));
    }

    constexpr bool try_advance(T new_value) noexcept(std::is_nothrow_move_assignable_v<T>) {
        if (std::cmp_greater(new_value, Max)) return false;
        return inner_.try_advance(std::move(new_value));
    }

    // A step of one in the direction of Cmp, as the bump of Monotonic.  An
    // ascending counter stays at most Max.  A descending counter starts at
    // most Max and moves down, so the bound holds for each step.  The step
    // always inlines, so a caller that tests the bound first folds the check
    // of the precondition.
    CRUCIBLE_INLINE constexpr void bump() noexcept
        requires(AscendingOrder<Cmp> || DescendingOrder<Cmp>)
    {
        CRUCIBLE_PRE(DescendingOrder<Cmp> || std::cmp_less(inner_.get(), Max));
        inner_.bump();
    }

    // The only way to move the value backward. The caller must ensure
    // nothing else observes or advances it across this call. The type
    // system cannot prove quiescence.  No other thread reads the counter
    // during the call.  The value stays at most Max, as at construction.
    constexpr void reset_under_quiescence(T value = T{}) noexcept(std::is_nothrow_move_constructible_v<T>) {
        CRUCIBLE_PRE(std::cmp_less_equal(value, Max));
        inner_.reset_under_quiescence(std::move(value));
    }
};

template <typename T, auto Max, typename Cmp>
    requires BoundedMonotoneCarrier<T, Max, Cmp>
[[nodiscard]] constexpr BoundedMonotonic<T, Max, Cmp>
mint_bounded_monotonic(T initial) noexcept(std::is_nothrow_move_constructible_v<T>) {
    return BoundedMonotonic<T, Max, Cmp>{std::move(initial)};
}

// Wide counter
//   A WideMonotonic is a count of 64 bits that only goes up, and its step
//   holds no check.  Two facts carry the order of the step:
//     - The count starts below wide_start_limit (2^62).  A start is a
//       WideStart, and its one door from a value checks the limit, one time
//       for each mint or reset.
//     - A step adds at least one and at most MaxStep (WideStepBound).  bump
//       adds one, and advance adds a WideStep.  Its door from a Ranged reads
//       the two bounds from the type, and its door from a value checks them.
//       A step of a plain integer does not compile, because its size has no
//       bound.
//   Each unit of the count stands for one item of work of the caller, such as
//   an iteration of a region or a slot of a ring.  Each item takes at least
//   one store, and a core does at most a few stores each nanosecond.  From a
//   start below 2^62, the count gets to the end of 64 bits only after more
//   than 3 * 2^62 items, which is more than 100 years of such work.  Thus no
//   step wraps the count, and a bump is one add.

// The start of a WideMonotonic: a value below wide_start_limit.  Each door
// gives a value below the limit, and no copy of bytes makes a start.
class [[nodiscard]] WideStart {
    std::uint64_t value_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr explicit WideStart(std::uint64_t value) noexcept : value_{value} {}

public:
    // The start of a new count.
    [[nodiscard]] static constexpr WideStart zero() noexcept { return WideStart{0}; }

    // The start at a value that the caller computed, such as the position of
    // a reset.  The check runs one time for each start, in each build and
    // under each contract semantic, because the unchecked step of the count
    // is sound only below the limit.
    [[nodiscard]] static constexpr WideStart check_below_limit(std::uint64_t value) noexcept {
        CRUCIBLE_FATAL_INVARIANT(value < wide_start_limit);
        return WideStart{value};
    }

    [[nodiscard]] constexpr std::uint64_t value() const noexcept { return value_; }
};

// A step of a WideMonotonic<MaxStep>: at least one and at most MaxStep.  The
// count adds it with no compare (the wide counter).  A count whose type holds
// the two bounds, a Ranged, takes the door of() with no check.  The door from a
// value checks the two bounds, in each build and under each contract semantic.
template <std::uint64_t MaxStep>
    requires WideStepBound<MaxStep>
class [[nodiscard]] WideStep {
    std::uint64_t value_ = 1;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr explicit WideStep(std::uint64_t value) noexcept : value_{value} {}

public:
    // The step of one item.
    [[nodiscard]] static constexpr WideStep one() noexcept { return WideStep{1}; }

    // The step of count items, whose type bounds it by 1 and MaxStep.  No check.
    template <std::int64_t Lo, std::int64_t Hi>
        requires(Lo >= 1 && static_cast<std::uint64_t>(Hi) <= MaxStep)
    [[nodiscard]] static constexpr WideStep of(::foundation::core::Ranged<Lo, Hi> count) noexcept {
        return WideStep{count.raw()};
    }

    // The step of value items, from 1 to MaxStep.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr WideStep check_within_bound(std::uint64_t value) noexcept {
        CRUCIBLE_FATAL_INVARIANT(value >= 1 && value <= MaxStep);
        return WideStep{value};
    }

    [[nodiscard]] constexpr std::uint64_t value() const noexcept { return value_; }
};

template <std::uint64_t MaxStep>
    requires WideStepBound<MaxStep>
[[nodiscard]] constexpr WideMonotonic<MaxStep> mint_wide_monotonic(WideStart start = WideStart::zero()) noexcept;

template <std::uint64_t MaxStep>
    requires WideStepBound<MaxStep>
class [[nodiscard]] WideMonotonic {
    Monotonic<std::uint64_t> inner_;
    // No byte route builds a count, so no count holds a value that no door
    // gave.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr explicit WideMonotonic(WideStart start) noexcept : inner_{mint_monotonic<std::uint64_t>(start.value())} {}

    template <std::uint64_t S>
        requires WideStepBound<S>
    friend constexpr WideMonotonic<S> mint_wide_monotonic(WideStart start) noexcept;

public:
    using value_type = std::uint64_t;
    using row_discipline = ::fixy::row_discipline::wide_monotonic<MaxStep>;
    using row_payload = Monotonic<std::uint64_t>;
    static constexpr std::uint64_t max_step() noexcept { return MaxStep; }

    constexpr WideMonotonic(WideMonotonic const&) = default;
    constexpr WideMonotonic(WideMonotonic&&) = default;
    WideMonotonic& operator=(WideMonotonic const&) = delete(
        "WideMonotonic only goes up. An assignment would move it backward. Use reset_under_quiescence to go back");
    WideMonotonic& operator=(WideMonotonic&&) = delete(
        "WideMonotonic only goes up. An assignment would move it backward. Use reset_under_quiescence to go back");

    [[nodiscard]] constexpr const std::uint64_t& get() const noexcept { return inner_.get(); }
    [[nodiscard]] constexpr const std::uint64_t& current() const noexcept { return inner_.current(); }

    // A step of one.  the wide counter proves that the step does not wrap,
    // so the step is one add, with no compare.
    CRUCIBLE_INLINE constexpr void bump() noexcept {
        inner_.impl_ = Monotonic<std::uint64_t>::graded_type{inner_.get() + std::uint64_t{1}};
    }

    // A step of step.value() items.  The step is at least one and at most
    // MaxStep, so the wide counter proves that it does not wrap, and the step
    // is one add, with no compare.
    CRUCIBLE_INLINE constexpr void advance(WideStep<MaxStep> step) noexcept {
        inner_.impl_ = Monotonic<std::uint64_t>::graded_type{inner_.get() + step.value()};
    }

    template <class Count>
        requires std::integral<Count>
    void step(Count) =
        delete("WideMonotonic: a step of a plain integer has no bound in its type, so it can wrap the count. Use bump");

    // The only way to move the count backward.  No other thread reads or
    // steps the count during the call.  The type system cannot prove that.
    // The start is below the limit, as at the mint.
    constexpr void reset_under_quiescence(WideStart start) noexcept { inner_.reset_under_quiescence(start.value()); }
};

template <std::uint64_t MaxStep>
    requires WideStepBound<MaxStep>
[[nodiscard]] constexpr WideMonotonic<MaxStep> mint_wide_monotonic(WideStart start) noexcept {
    return WideMonotonic<MaxStep>{start};
}

template <typename T>
    requires std::move_constructible<T>
[[nodiscard]] constexpr WriteOnce<T> mint_write_once() noexcept;

template <typename T>
class [[nodiscard]] WriteOnce {
    std::optional<T> value_;

    constexpr WriteOnce() = default;

    template <typename U>
        requires std::move_constructible<U>
    friend constexpr WriteOnce<U> mint_write_once() noexcept;

public:
    using value_type = T;
    using row_discipline = ::fixy::row_discipline::write_once;
    using row_payload = T;

    // An assignment would empty a set slot, and set would then succeed a
    // second time.
    constexpr WriteOnce(WriteOnce const&) = default;
    constexpr WriteOnce(WriteOnce&&) = default;
    WriteOnce& operator=(WriteOnce const&) =
        delete("WriteOnce is set at most once. An assignment would empty or overwrite a set slot.");
    WriteOnce& operator=(WriteOnce&&) =
        delete("WriteOnce is set at most once. An assignment would empty or overwrite a set slot.");

    // Sets the value one time, and gives the view of it: a Ref of the value
    // with the fresh brand of the call, so the setter reads the value with no
    // test.  A second set ends the process.  The pack refuses each explicit
    // argument, so no caller names the brand.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    constexpr ::foundation::core::Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>
    set(T v) & noexcept(std::is_nothrow_move_constructible_v<T>) {
        CRUCIBLE_PRE(!value_.has_value());
        value_.emplace(std::move(v));
        // The emplace above states it, so the check is an oracle of the test
        // builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, value_.has_value());
        return ::foundation::core::WriteOnceRefDoor::lend_<Fresh>(*std::as_const(value_));
    }
    template <class... Rest>
    void set(Rest&&...) && = delete("a temporary slot ends at the end of the statement, and the view of its value "
                                    "with it: set a slot that has a name");

    // Sets the value when the slot is empty, and gives its view.  A slot that
    // holds a value gives none and keeps its value.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    constexpr ::foundation::core::Option<
        ::foundation::core::Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>>
    try_set(T v) & noexcept(std::is_nothrow_move_constructible_v<T>) {
        using Held = ::foundation::core::Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>;
        if (value_.has_value()) return ::foundation::core::Option<Held>{::foundation::core::none};
        value_.emplace(std::move(v));
        return ::foundation::core::Option<Held>::some(
            ::foundation::core::WriteOnceRefDoor::lend_<Fresh>(*std::as_const(value_)));
    }
    template <class... Rest>
    void try_set(Rest&&...) && = delete("a temporary slot ends at the end of the statement, and the view of its "
                                        "value with it: set a slot that has a name");

    // The view of the value, or none before the set.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] constexpr ::foundation::core::Option<
        ::foundation::core::Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>>
    get() const& noexcept {
        using Held = ::foundation::core::Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>;
        if (!value_.has_value()) return ::foundation::core::Option<Held>{::foundation::core::none};
        return ::foundation::core::Option<Held>::some(::foundation::core::WriteOnceRefDoor::lend_<Fresh>(*value_));
    }
    template <class... Rest>
    void get(Rest&&...) const&& = delete("a temporary slot ends at the end of the statement, and the view of its "
                                         "value with it: read a slot that has a name");

    [[nodiscard]] constexpr bool has_value() const noexcept { return value_.has_value(); }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return value_.has_value(); }
};

template <typename T>
    requires std::move_constructible<T>
[[nodiscard]] constexpr WriteOnce<T> mint_write_once() noexcept {
    return WriteOnce<T>{};
}

// nullptr is the unset sentinel, which is what collapses storage to
// exactly sizeof(T*) and is why a null argument is never publishable.

template <typename Ptr>
    requires SlotPointer<Ptr>
[[nodiscard]] constexpr WriteOnceNonNull<Ptr> mint_write_once_non_null() noexcept;

template <typename Ptr>
class WriteOnceNonNull {
    static_assert(std::is_pointer_v<Ptr>, "[WriteOnceNonNull_NonPointer_Type] WriteOnceNonNull requires "
                                          "a pointer type argument (e.g. WriteOnceNonNull<MyClass*>). "
                                          "The nullptr-sentinel strategy that makes this primitive "
                                          "zero-overhead is meaningful only for pointer types; for "
                                          "single-set slots over non-pointer values use WriteOnce<T> "
                                          "(sizeof(T) + 1 byte std::optional tag).");
};

// The slot holds the address of an object that a Ref named.  Bytes can hold
// each other address too, so the slot refuses a lifetime start over bytes.
template <typename T>
class [[nodiscard]][[= ::foundation::lifetime::no_start_over_bytes{}]] WriteOnceNonNull<T*> {
    T* ptr_ = nullptr;

    constexpr WriteOnceNonNull() noexcept = default;

    template <typename P>
        requires SlotPointer<P>
    friend constexpr WriteOnceNonNull<P> mint_write_once_non_null() noexcept;

public:
    using value_type = T*;
    using pointee_type = T;
    using row_discipline = ::fixy::row_discipline::write_once_non_null;
    using row_payload = T*;

    constexpr WriteOnceNonNull(WriteOnceNonNull const&) noexcept = default;
    constexpr WriteOnceNonNull(WriteOnceNonNull&&) noexcept = default;
    WriteOnceNonNull& operator=(WriteOnceNonNull const&) =
        delete("WriteOnceNonNull is set at most once. An assignment would empty or overwrite a set slot.");
    WriteOnceNonNull& operator=(WriteOnceNonNull&&) =
        delete("WriteOnceNonNull is set at most once. An assignment would empty or overwrite a set slot.");

    // Sets the slot to the object of the Ref one time, and gives the Ref back
    // as the view of the object.  A Ref names an object, so no set writes the
    // null sentinel.  A second set ends the process.
    template <::foundation::brand::IsBrand Brand>
    constexpr ::foundation::core::Ref<T, Brand> set(::foundation::core::Ref<T, Brand> object) & noexcept {
        CRUCIBLE_PRE(ptr_ == nullptr);
        ptr_ = __builtin_addressof(*object);
        return object;
    }
    template <class... Rest>
    void set(Rest&&...) && = delete("a temporary slot ends at the end of the statement: set a slot that has a name");

    // Sets the slot when it is empty, and gives the Ref back.  A slot that
    // holds an object gives none and keeps its object.
    template <::foundation::brand::IsBrand Brand>
    constexpr ::foundation::core::Option<::foundation::core::Ref<T, Brand>>
    try_set(::foundation::core::Ref<T, Brand> object) & noexcept {
        using Held = ::foundation::core::Ref<T, Brand>;
        if (ptr_ != nullptr) return ::foundation::core::Option<Held>{::foundation::core::none};
        ptr_ = __builtin_addressof(*object);
        return ::foundation::core::Option<Held>::some(object);
    }
    template <class... Rest>
    void try_set(Rest&&...) && = delete("a temporary slot ends at the end of the statement: set a slot that has a "
                                        "name");

    // The object as a Ref with the fresh brand of the call, or none before
    // the set.  The pack refuses each explicit argument.
    template <class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
    [[nodiscard]] constexpr ::foundation::core::Option<
        ::foundation::core::Ref<T, ::foundation::brand::undeducible_brand_t<Fresh>>>
    get() const& noexcept {
        using Held = ::foundation::core::Ref<T, ::foundation::brand::undeducible_brand_t<Fresh>>;
        if (ptr_ == nullptr) return ::foundation::core::Option<Held>{::foundation::core::none};
        return ::foundation::core::Option<Held>::some(::foundation::core::WriteOnceRefDoor::lend_<Fresh>(*ptr_));
    }
    template <class... Rest>
    void get(Rest&&...) const&& = delete("a temporary slot ends at the end of the statement: read a slot that has a "
                                         "name");

    [[nodiscard]] constexpr bool has_value() const noexcept { return ptr_ != nullptr; }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return ptr_ != nullptr; }
};

template <typename Ptr>
    requires SlotPointer<Ptr>
[[nodiscard]] constexpr WriteOnceNonNull<Ptr> mint_write_once_non_null() noexcept {
    return WriteOnceNonNull<Ptr>{};
}

// Pinned because the atomic is the identity of the counter. Moving it
// would fork the monotonic sequence across two atomics.
//
// alignas(64) hoists cache-line isolation into the type. Every advance
// invalidates the reader's line, so an embedder that shares that line
// with unrelated state pays for it on every step. Placing the
// alignment here makes an embedder that forgets it safe anyway, at a
// cost of one cache line per counter.
//
// The counter is a cell of its value: its one atomic is private, each step of
// it is atomic, and a value that one thread stores, another thread loads.  So
// the class states payload_cell{} (foundation/Transfer.h), and it holds each
// transfer property, the shared write included, exactly when T is Sendable.
//
// Writer of a counter
//   The second type argument names the writer, and the counter holds its
//   value in the cell of the Atomic family of that writer
//   (foundation/core/Atomic.h).  So a model check of the family reaches each
//   counter.
//
//   - void names a counter that each thread can advance, with a
//     compare-and-swap of acquire and release order.  Its cell is Atomic<T>.
//   - A SoleWriterProof<Owner, Role> names a counter of one writer, the
//     holder of that proof (the proof of the one writer of
//     foundation/SoleWriterProof.h).  Its cell is the cell of an owner,
//     Atomic<T, SoleWriterProof<Owner, Role>>, which has no read-modify-write.
//     So each door of many writers is deleted on it, and each read and write
//     of the one writer takes the proof: the publishes, the relaxed read of
//     its own value (peek_relaxed) and the reset.  Only Owner makes the
//     proof, so a proof of another owner or another role has no overload.
//   - Counter (foundation/core/Atomic.h) names a counter of tickets that
//     publishes no data, such as the head of a ring of many producers.  Its
//     cell is the count of the family.  A thread takes a ticket with the
//     seed of the counter (load_seed) and its swap of relaxed order, and the
//     count gives the reason that the relaxed read carries no data.
//
//   A counter of many writers has no relaxed read of its value, because a
//   writer there reads values that a different thread stored.

// The proof of the one writer of a counter (the proof of the one writer of
// foundation/SoleWriterProof.h).
using ::foundation::SoleWriterProof;

// True when the writer of a counter is the proof of one writer (the writer of
// a counter).
template <typename Writer>
inline constexpr bool names_sole_writer_v = false;
template <class Owner, class Role>
inline constexpr bool names_sole_writer_v<SoleWriterProof<Owner, Role>> = true;

// The gate of the reads and the writes of the one writer of a counter:
// peek_relaxed, advance_sole_writer_from, advance_sole_writer_by_proof,
// advance_sole_writer_by_proof_from and the reset with a proof.  Each of the
// members asks for this one concept, so a stronger gate changes one place.
template <typename Writer>
concept SoleWriterCounter = names_sole_writer_v<Writer>;

// The gate of the doors of a counter of many writers that publish:
// try_advance, advance, bump_by, bump, the compare-and-swap forms and the
// reset with no proof (the writer of a counter).
template <typename Writer>
concept SharedCounter = std::is_void_v<Writer>;

// The gate of the seed of a counter of tickets (the writer of a counter).
template <typename Writer>
concept TicketCounter = std::same_as<Writer, ::foundation::core::Counter>;

template <typename T, typename Writer = void, typename Cmp = ::foundation::core::Ascending>
    requires std::is_trivially_copyable_v<T>
[[nodiscard]] constexpr AtomicMonotonic<T, Writer, Cmp> mint_atomic_monotonic(T initial) noexcept;

template <typename T, typename Writer, typename Cmp>
    requires std::is_trivially_copyable_v<T>
class [[nodiscard]][[= ::foundation::transfer::payload_cell{}]] alignas(64) AtomicMonotonic
    : ::foundation::Pinned<AtomicMonotonic<T, Writer, Cmp>> {
    static_assert(SharedCounter<Writer> || SoleWriterCounter<Writer> || TicketCounter<Writer>,
                  "AtomicMonotonic<T, Writer, Cmp>: the writer is void, for a counter that each thread can advance, "
                  "SoleWriterProof<Owner, Role>, for a counter of one writer, or Counter, for a counter of tickets "
                  "that publishes no data (the writer of a counter)");
    static_assert(::foundation::core::AtomicValue<T>,
                  "AtomicMonotonic<T, Writer, Cmp>: the counter holds T in a cell of the Atomic family "
                  "(foundation/core/Atomic.h), so T has one bit pattern for each value, and its atomic steps take "
                  "no lock");
    static_assert(::foundation::core::OrderOf<Cmp, T>,
                  "AtomicMonotonic<T, Writer, Cmp>: Cmp is no order of T that states its laws (OrderOf of "
                  "foundation/core/Order.h), so a step of the counter has no direction");

    // The proof type of the publishes of the one writer: the writer itself.  A
    // counter of many writers names a class that no code can make, so its
    // declarations stay well formed, and their gate removes them.
    struct no_sole_writer_ final {
        no_sole_writer_() = delete("a counter of many writers has no proof of one writer");
    };
    using sole_writer_proof_ = std::conditional_t<SoleWriterCounter<Writer>, Writer, no_sole_writer_>;

    // The cell of the Atomic family of the writer (the writer of a counter).
    using cell_type = ::foundation::core::Atomic<T, Writer>;

    cell_type value_;
    // The bytes after the cell to the end of its line, so the counter holds no
    // padding byte.  A list of more than padded_list_limit holders of a
    // counter, such as the lanes of a merge ring, then compiles
    // (foundation/core/Scalar.h).  A cell of the Atomic family takes no lock,
    // so it is at most 16 bytes, and the pad is never empty.
    ::foundation::core::FixedArray<std::uint8_t, 64 - sizeof(cell_type)> const pad_{};

    static constexpr bool kIsLess = AscendingOrder<Cmp>;
    static constexpr bool kIsGreater = DescendingOrder<Cmp>;
    static constexpr bool kFastPathEligible = std::integral<T> && (kIsLess || kIsGreater);

    constexpr explicit AtomicMonotonic(T initial) noexcept : value_{initial} {}

    template <typename U, typename W, typename C>
        requires std::is_trivially_copyable_v<U>
    friend constexpr AtomicMonotonic<U, W, C> mint_atomic_monotonic(U initial) noexcept;

    // The value that a compare-and-swap read: true when it stored, and else
    // the value of its refusal goes into expected.
    [[nodiscard]] static bool stored_or_seen_(
        ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::CasRefusal<T>> const& outcome,
        T& expected) noexcept {
        return outcome.match([](::foundation::core::Unit) noexcept { return true; },
                             [&expected](::foundation::core::CasRefusal<T> refusal) noexcept {
                                 expected = refusal.observed;
                                 return false;
                             });
    }

public:
    using value_type = T;
    using comparator_type = Cmp;
    using row_discipline = ::fixy::row_discipline::atomic_monotonic<Cmp>;
    using row_payload = T;
    using writer_type = Writer;
    // The sure room of the counter in a proof of a wait (foundation/alloc/PlaceFacts.h).  A place is a
    // value that the counter did not reach.  A step waits for no reader, and the value keeps each step
    // before it, so a reader that waits for a value sees each later one too.  So a counter of an
    // unsigned number is full only at the end of its type.  A counter of another type states one place.
    static constexpr std::size_t sure_room = [] consteval noexcept {
        if constexpr (std::unsigned_integral<T> && sizeof(T) <= sizeof(std::size_t)) {
            return std::size_t{::foundation::core::max_of<T>};
        } else {
            return std::size_t{1};
        }
    }();

    // The seed of a counter of tickets (the writer of a counter): the seed of
    // its count (foundation/core/Atomic.h), and a swap that keeps the counter
    // monotonic.  It reads its counter when it is built, and it steps only its
    // counter.
    class [[nodiscard]] Seed final {
        typename cell_type::Seed seed_;

    public:
        // The seed of counter: one read of the counter with relaxed order.
        explicit Seed(AtomicMonotonic& counter) noexcept : seed_{counter.value_} {}

        Seed(Seed const&) = delete("a seed belongs to one loop of one counter");
        Seed& operator=(Seed const&) = delete("a seed belongs to one loop of one counter");
        ~Seed() = default;

        // The value that the seed read.  A counter of tickets publishes no
        // data, so the value carries none.
        [[nodiscard]] T value() const noexcept { return seed_.value(); }

        // Reads the counter again, with relaxed order.
        void reload() noexcept { seed_.reload(); }

        // A weak compare-and-swap of relaxed order from the value of the seed
        // to desired, which must be ahead of it under Cmp.  A failure reads
        // the counter into the seed.  It can fail with no other writer, so a
        // caller runs it in a loop.
        [[nodiscard]] bool advance_weak_relaxed(T desired) noexcept {
            CRUCIBLE_PRE(Cmp{}(seed_.value(), desired));
            return seed_.cas_weak_relaxed(desired);
        }
    };

    // The value, with acquire order: the read of each thread.  It pairs with
    // the release half of each write.  A read that takes an order as an
    // argument does not exist: the order of each read is in its name.
    [[nodiscard]] T get() const noexcept { return value_.load_acquire(); }

    template <class Order = int>
    T load(Order) const noexcept = delete(
        "AtomicMonotonic: the order of a read is in its name.  get() reads with acquire order, peek_relaxed(proof) is "
        "the read of the one writer of its own value, and load_seed() seeds the swap of a counter of tickets");

    // Relaxed is sound only because the caller is the one writer of this
    // counter and reads its own value, and the proof shows it.  A reader on
    // another thread needs get(), whose acquire pairs with the release of
    // each publish.
    [[nodiscard]] T peek_relaxed(sole_writer_proof_ const& proof) const noexcept
        requires SoleWriterCounter<Writer>
    {
        return value_.load_owned(proof);
    }
    T peek_relaxed() const noexcept
        requires(!SoleWriterCounter<Writer>)
    = delete("AtomicMonotonic::peek_relaxed: a counter of many writers has no thread that reads its own last store. "
             "Read it with get(), or take a ticket of a counter of tickets with load_seed()");
    T peek_relaxed() const noexcept
        requires SoleWriterCounter<Writer>
    = delete("AtomicMonotonic::peek_relaxed: the relaxed read of a counter of one writer takes the proof of that "
             "writer, because only its own value needs no order.  A thread that holds no proof reads with get()");

    T load_relaxed() const noexcept = delete(
        "AtomicMonotonic::load_relaxed: no counter gives a relaxed read with no proof.  Read with get(), read the own "
        "value of the one writer with peek_relaxed(proof), or take a ticket of a counter of tickets with load_seed()");

    // The seed of a loop that takes a ticket of a counter of tickets, with
    // relaxed order (the writer of a counter).  The seed refers to the
    // counter, so a temporary counter makes no seed.
    [[nodiscard]] Seed load_seed() & noexcept
        requires TicketCounter<Writer>
    {
        return Seed{*this};
    }
    Seed load_seed() && = delete("a seed refers to its counter, and a temporary counter ends at the end of the full "
                                 "expression");

    [[nodiscard]] bool try_advance(T new_value) noexcept
        requires SharedCounter<Writer>
    {
        if constexpr (kFastPathEligible && kIsLess) {
            const T prev = value_.fetch_max_acq_rel(new_value);
            return prev < new_value;
        } else if constexpr (kFastPathEligible && kIsGreater) {
            const T prev = value_.fetch_min_acq_rel(new_value);
            return prev > new_value;
        } else {
            Cmp cmp;
            T observed = value_.load_acquire();
            while (cmp(observed, new_value)) {
                if (stored_or_seen_(value_.cas_weak_acq_rel(observed, new_value), observed)) return true;
            }
            return false;
        }
    }
    bool try_advance(T new_value) noexcept
        requires(!SharedCounter<Writer>)
    = delete("AtomicMonotonic::try_advance: the counter takes no write of many writers.  The one writer of a "
             "counter of one writer publishes with its proof (advance_sole_writer_*), and a counter of tickets takes "
             "a ticket with load_seed()");

    // Safe with many writers.  The value it replaces is read in the same
    // atomic step as the replacement, and the precondition holds on that
    // value, so a writer that another writer overtook fails the check.
    // fetch_max and fetch_min never store a value behind the current one,
    // and the compare-exchange loop checks before it stores.
    void advance(T new_value) noexcept
        requires SharedCounter<Writer>
    {
        if constexpr (kFastPathEligible && kIsLess) {
            const T replaced = value_.fetch_max_acq_rel(new_value);
            CRUCIBLE_PRE(replaced < new_value);
        } else if constexpr (kFastPathEligible && kIsGreater) {
            const T replaced = value_.fetch_min_acq_rel(new_value);
            CRUCIBLE_PRE(replaced > new_value);
        } else {
            Cmp cmp;
            T observed = value_.load_acquire();
            do {
                CRUCIBLE_PRE(cmp(observed, new_value));
            } while (!stored_or_seen_(value_.cas_weak_acq_rel(observed, new_value), observed));
        }
    }
    void advance(T new_value) noexcept
        requires(!SharedCounter<Writer>)
    = delete("AtomicMonotonic::advance: the counter takes no write of many writers.  The one writer of a counter of "
             "one writer publishes with its proof (advance_sole_writer_*), and a counter of tickets takes a ticket "
             "with load_seed()");

    // For the one thread that writes this counter, such as the producer
    // of a single-producer ring.  The proof is the writer that the type of
    // the counter names (the writer of a counter), so a thread that holds no
    // such proof has no overload.  current is the value that the counter
    // holds, from that thread's own load or its own copy of its last store.
    // The precondition compares two values in registers, so it folds to one
    // compare where the step is visibly forward, and a step that wraps past
    // the end of T still fails it.  The check after it makes sure that
    // current is the stored value, in each build.  It reads the counter with
    // a relaxed load, which is correct because the caller is the one writer.
    // The check is CRUCIBLE_FATAL_INVARIANT, because an [[assume]] of the
    // ignore semantic cannot hold the load.  The store is a plain release
    // with no locked instruction.  Two writers use advance instead: between
    // the check and the store here, another writer can pass the new value.
    // A counter of many writers has no such write, so the member asks for
    // the gate of the one writer, as peek_relaxed does.
    void advance_sole_writer_from(sole_writer_proof_ const& proof, T current, T new_value) noexcept
        requires SoleWriterCounter<Writer>
    {
        CRUCIBLE_PRE(Cmp{}(current, new_value));
        // Equal under the order, which asks of T no operator==.  The relaxed
        // load reads the own last store of the one writer.
        T const stored = value_.load_owned(proof);
        CRUCIBLE_FATAL_INVARIANT(!Cmp{}(current, stored) && !Cmp{}(stored, current));
        value_.store_release(proof, new_value);
    }
    template <class Owner, class Role>
    void advance_sole_writer_from(SoleWriterProof<Owner, Role> const& /*proof*/, T current, T new_value) noexcept
        requires(!SoleWriterCounter<Writer>)
    = delete("AtomicMonotonic::advance_sole_writer_from: a counter of many writers has no one writer, and a second "
             "writer can pass the new value between the check and the store.  Use advance, or name the proof of "
             "the one writer as the writer of a counter of one writer");

    // The checked publish of the one writer that keeps a copy of the counter
    // on a line of its own, such as the producer of a ring.  own is that
    // copy, and it holds the value of the counter, as for
    // advance_sole_writer_by_proof.  The call checks the counter against
    // current as the form above does, so the check proves that own holds
    // current too.  Then own steps from current, so the step check compares
    // two values in registers, and the call loads own no second time after
    // the store of the counter.
    void advance_sole_writer_from(sole_writer_proof_ const& proof, T current, T new_value,
                                  Monotonic<T, Cmp>& own) noexcept
        requires SoleWriterCounter<Writer>
    {
        advance_sole_writer_from(proof, current, new_value);
        own.advance_from_checked_(current, new_value);
    }
    template <class Owner, class Role>
    void advance_sole_writer_from(SoleWriterProof<Owner, Role> const& /*proof*/, T current, T new_value,
                                  Monotonic<T, Cmp>& own) noexcept
        requires(!SoleWriterCounter<Writer>)
    = delete("AtomicMonotonic::advance_sole_writer_from: a counter of many writers has no one writer for a copy to "
             "follow.  Use advance, or name the proof of the one writer as the writer of a counter of one writer");

    // The publish of the one writer that holds the proof that the type of the
    // counter names (the writer of a counter).  own is the copy of the
    // counter that the
    // writer keeps on a line of its own, and it holds the value of the
    // counter.  The step check compares own and new_value in registers, in
    // each build and under each contract semantic.  Then own steps from the
    // value that the check read, so the order check of that step compares the
    // same two registers, and the optimizer folds it into the step check.
    // The store is a plain release, and the call
    // loads nothing from the counter, so a reader that polls the line of the
    // counter costs the writer no transfer of that line.
    CRUCIBLE_INLINE void advance_sole_writer_by_proof(sole_writer_proof_ const& proof, Monotonic<T, Cmp>& own,
                                                      T new_value) noexcept
        requires SoleWriterCounter<Writer>
    {
        T const current = own.get();
        CRUCIBLE_FATAL_INVARIANT(Cmp{}(current, new_value));
        own.advance_from_checked_(current, new_value);
        value_.store_release(proof, new_value);
    }
    template <class Owner, class Role>
    void advance_sole_writer_by_proof(SoleWriterProof<Owner, Role> const& /*proof*/, Monotonic<T, Cmp>& own,
                                      T new_value) noexcept
        requires(!SoleWriterCounter<Writer>)
    = delete("AtomicMonotonic::advance_sole_writer_by_proof: a counter of many writers has no one writer for a proof "
             "to name.  Use advance, or name the proof of the one writer as the writer of a counter of one writer");

    // The publish of the one writer with a wide copy (the wide counter).  own
    // holds the value of the counter, as for advance_sole_writer_by_proof.
    // own steps by step with one add, and the counter takes the value of own
    // with a plain release store.  The step is at least one and at most
    // MaxStep, and own started below wide_start_limit, so the step moves own
    // forward and does not wrap.  The type proves the order of the publish,
    // so the call holds no step check, and it loads nothing from the counter.
    // The order of the counter goes up (Cmp puts 0 before 1), as the order of
    // a wide copy does.
    template <std::uint64_t MaxStep>
    CRUCIBLE_INLINE void advance_sole_writer_by_wide_step(sole_writer_proof_ const& proof, WideMonotonic<MaxStep>& own,
                                                          WideStep<MaxStep> step) noexcept
        requires SoleWriterCounter<Writer> && std::same_as<T, std::uint64_t> && (Cmp{}(T{0}, T{1}))
    {
        own.advance(step);
        value_.store_release(proof, own.get());
    }

    // The publish of the one writer from a value of the counter that the
    // writer knows from its own state, such as the consumer of a ring that
    // defers the publish of its tail and keeps the count of the pops since the
    // last one.  The proof names the one writer, as for
    // advance_sole_writer_by_proof, so current is the stored value.  The step
    // check compares current and new_value in registers, in each build and
    // under each contract semantic.  The store is a plain release, and the call
    // loads nothing from the counter.
    CRUCIBLE_INLINE void advance_sole_writer_by_proof_from(sole_writer_proof_ const& proof, T current,
                                                           T new_value) noexcept
        requires SoleWriterCounter<Writer>
    {
        CRUCIBLE_FATAL_INVARIANT(Cmp{}(current, new_value));
        value_.store_release(proof, new_value);
    }
    template <class Owner, class Role>
    void advance_sole_writer_by_proof_from(SoleWriterProof<Owner, Role> const& /*proof*/, T current,
                                           T new_value) noexcept
        requires(!SoleWriterCounter<Writer>)
    = delete("AtomicMonotonic::advance_sole_writer_by_proof_from: a counter of many writers has no one writer for a "
             "proof to name.  Use advance, or name the proof of the one writer as the writer of a counter of one "
             "writer");

    // delta is a magnitude, not a signed step. Cmp fixes the direction:
    // Ascending adds and Descending subtracts. A negative delta would
    // step the counter against Cmp and break monotonicity, which is
    // what the first precondition rules out. The check is vacuous for
    // unsigned T.  A step past the end of T would wrap the counter to
    // the other end, which is the other way to go backward.  The second
    // precondition holds on the value the step replaces, which the same
    // compare-exchange that stores the step reads, and it is checked
    // before the store.
    [[nodiscard]] T bump_by(T delta) noexcept
        requires SharedCounter<Writer> && std::integral<T> && (kIsLess || kIsGreater)
    {
        CRUCIBLE_PRE(::foundation::decide::non_negative(delta));
        // Each writer of the counter reads a value that a different thread
        // can have stored, so the seed and the failure of the compare-and-
        // swap read with acquire order.
        T observed = value_.load_acquire();
        for (;;) {
            if constexpr (kIsLess) {
                CRUCIBLE_PRE(::foundation::decide::no_overflow_sum(observed, delta));
            } else {
                CRUCIBLE_PRE(observed >= static_cast<T>(std::numeric_limits<T>::min() + delta));
            }
            const T stepped = kIsLess ? static_cast<T>(observed + delta) : static_cast<T>(observed - delta);
            // A swap that stores leaves observed as it was: the value that the
            // step replaced.
            if (stored_or_seen_(value_.cas_weak_acq_rel(observed, stepped), observed)) {
                return observed;
            }
        }
    }
    T bump_by(T delta) noexcept
        requires(!SharedCounter<Writer>)
    = delete("AtomicMonotonic::bump_by: the counter takes no write of many writers.  The one writer of a counter of "
             "one writer publishes with its proof (advance_sole_writer_*), and a counter of tickets takes a ticket "
             "with load_seed()");

    [[nodiscard]] T bump() noexcept
        requires SharedCounter<Writer> && std::integral<T> && (kIsLess || kIsGreater)
    {
        return bump_by(T{1});
    }
    T bump() noexcept
        requires(!SharedCounter<Writer>)
    = delete("AtomicMonotonic::bump: the counter takes no write of many writers.  The one writer of a counter of one "
             "writer publishes with its proof (advance_sole_writer_*), and a counter of tickets takes a ticket with "
             "load_seed()");

    // The only way to move the counter backward, and the reason
    // Pinned does not make reset impossible. Safe only when every
    // thread touching the counter is quiescent. The caller owns that
    // precondition, because the type system cannot prove it.  The reset
    // of a counter of one writer takes the proof of that writer, and a
    // counter of tickets has no store.
    void reset_under_quiescence(T value = T{}) noexcept
        requires SharedCounter<Writer>
    {
        value_.store_release(value);
    }
    void reset_under_quiescence(sole_writer_proof_ const& proof, T value = T{}) noexcept
        requires SoleWriterCounter<Writer>
    {
        value_.store_release(proof, value);
    }
    void reset_under_quiescence(T value = T{}) noexcept
        requires(!SharedCounter<Writer>)
    = delete("AtomicMonotonic::reset_under_quiescence: the reset of a counter of one writer takes the proof of that "
             "writer, and a counter of tickets has no store");

    // Compare-and-swap forms.  Each advances the counter from EXPECTED
    // to DESIRED, and DESIRED must be ahead of EXPECTED under Cmp.  The
    // order of each form is in its name, so no caller gives an order, and
    // no form takes a failure order that the standard forbids.

    // Strong.  acq_rel on success, acquire on failure.  A failure writes the
    // value that it read into EXPECTED.
    [[nodiscard]] bool compare_exchange_advance_acq_rel(T& expected, T desired) noexcept
        requires SharedCounter<Writer> && (kIsLess || kIsGreater)
    {
        CRUCIBLE_PRE(Cmp{}(expected, desired));
        return stored_or_seen_(value_.cas_acq_rel(expected, desired), expected);
    }

    // Weak, for a loop: it can fail with no other writer.  acq_rel on
    // success, acquire on failure.  A failure writes the value that it read
    // into EXPECTED.
    [[nodiscard]] bool compare_exchange_advance_weak_acq_rel(T& expected, T desired) noexcept
        requires SharedCounter<Writer> && (kIsLess || kIsGreater)
    {
        CRUCIBLE_PRE(Cmp{}(expected, desired));
        return stored_or_seen_(value_.cas_weak_acq_rel(expected, desired), expected);
    }

    // Strong.  seq_cst on success, relaxed on failure: the order of the top
    // of the Chase-Lev deque (Le, Pop, Cohen and Zappa Nardelli, PPoPP
    // 2013).  The owner and a thief race for the last item at top, and the
    // single total order of the seq_cst operations with the fences of the
    // deque decides which one takes it.  A failure only gives up the item,
    // and it reads with relaxed order, so it gives no value.
    [[nodiscard]] bool compare_exchange_advance_seq_cst(T expected, T desired) noexcept
        requires SharedCounter<Writer> && (kIsLess || kIsGreater)
    {
        CRUCIBLE_PRE(Cmp{}(expected, desired));
        return value_.cas_seq_cst(expected, desired).is_ok();
    }
};

template <typename T, typename Writer, typename Cmp>
    requires std::is_trivially_copyable_v<T>
[[nodiscard]] constexpr AtomicMonotonic<T, Writer, Cmp> mint_atomic_monotonic(T initial) noexcept {
    return AtomicMonotonic<T, Writer, Cmp>{initial};
}

template <typename T>
using MaxObserved = AtomicMonotonic<T, void, ::foundation::core::Ascending>;

}  // namespace fixy
