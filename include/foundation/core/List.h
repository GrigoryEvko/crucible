#pragma once

// The fixed list of the Region family: at most N elements inline, with a
// count that changes.
//
//   FixedList<T, N>     at most N elements in the object itself, in the order
//                       of their appends
//   Full<T>             the error of an append into a full list
//                       (foundation/core/Full.h).  For a linear T it holds
//                       the value, so the caller gets the value back.  For
//                       each other T it is empty, and the value ends with the
//                       refusal
//
// Operations
//   size()              the count of elements, at most N
//   append(value)       puts the value after the last element, and gives the
//                       Index<N> of the element, or Full<T> when the list holds
//                       N elements: one compare
//   insert(index, value)
//                       puts the value before the element at the index, or
//                       after the last element at size(), and moves each later
//                       element one place up.  It gives Unit, or Full<T>
//   set(index, value)   puts the value in the place of the element at the index
//                       and then ends the old element
//   exchange(index, value)
//                       as set, and gives the old element back
//   update(index, body) gives body a copy of the element at the index, assigns
//                       the copy back, and gives the result of body
//   remove(index)       moves the element at the index out as an Option<T> and
//                       moves each later element one place down, or gives no
//                       value at or past size()
//   take_last()         moves the last element out as an Option<T>, or gives
//                       no value for an empty list: one compare
//   move_to_back_if(accepts)
//                       moves the first element that accepts takes to the back
//                       of the list, and gives it as an Option of a Ref of a
//                       const element, or no value when accepts takes none:
//                       one scan, as for the order of use of a cache
//   std::move(list).drain(body)
//                       gives each element to body by value, in order, and ends
//                       the list
//   map_list(std::move(list), fn)
//                       each element through fn, in order, into a new list of
//                       the same capacity, with no Option: the count of the
//                       result is the count of the list.  try_map_list takes a
//                       fn that gives a Result, and the first error of fn is
//                       its result
//   map_list_copies(list, fn)
//                       a copy of each element of a named list through fn, in
//                       order, into a new list of the same capacity, as
//                       map_list.  The list stays, and no element moves, so it
//                       takes an element that copies as its bytes
//   widen_list<N>(std::move(list))
//                       each element, in order, into a new list of a capacity
//                       N at least the capacity of the list, with no Option:
//                       the count of the list is at most its capacity, so at
//                       most N.  A smaller N is refused at compile time
//   fill_list<N>(fn)    the value of fn for each position of IndexRange<N>
//                       whose Option holds one, in the order of the
//                       positions, into a new list of the capacity N, with no
//                       Option and no check: fn gives one Option for each of
//                       the N positions, so the list takes at most N values
//   std::move(list).expect_empty(why)
//                       ends an empty list, and ends the process with why
//                       when the list still holds an element.  A list of a
//                       linear element ends here
//   clear()             ends each element.  Only an element that a holder can
//                       drop has it, because the end of a linear element
//                       would lose what it proves
//   view()              the View<T const> of the elements.  A View of a
//                       temporary list is refused
//   for (x : list)      each element for a read, in order
//   get(position)       the element at position for a read, as an Option of a
//                       Ref, or no value at or past size(): one compare
//   reverse(), windows<W>() and chunks<W>()
//                       the iteration verbs of the View of the elements.  No
//                       type holds the count of a list, so it has no indices()
//                       and no enumerate().  view(), the loop, get and the
//                       iteration verbs come from the base RunReadVerbs of
//                       foundation/core/Array.h
//   with_mut(std::move(list), body)
//                       the frame door: body gets the ViewMut of the elements,
//                       and the door gives the list back
//                       (foundation/core/Frame.h)
//
// The Ref of one call of get() has the fresh brand of that call.
//
// Writers
//   A door that lends a written element in place would give two writers of one
//   element: another name of the list, such as a capture, a helper or a Ref,
//   calls the door again, or ends the element that the first writer holds.  So
//   a list lends no written element in place, and update gives the body a copy
//   of the element.  A body that writes or takes many elements takes the list
//   by move: with_mut holds the list in its frame, and drain does so too or
//   leaves the list with no counted element, so no other name of the list has an
//   element.  An index at or past size() ends the process
//   at set, exchange and update, because no type holds the count of a list.
//
// Code of the caller in a value door
//   An element can reach its list, through a static list, a Ref or a guard that
//   takes itself out of a registry.  So a value door runs the code of an
//   element only while the list holds a live element in each slot that it
//   counts.  This code is:
//     append           the move of the value, before the count takes it
//     insert, remove   the move and the assignment of each later element, and
//                      in remove the end of the last one, after the count
//                      drops it.  A later element is moved from in between
//     set, exchange    the move and the assignment.  The old element ends
//                      after the new one is in the slot
//     update           the copy, the body and the assignment of the copy
//     take_last        the move, and the end of the moved-from element, after
//                      the count drops it
//     clear, the assignment and the end of a list
//                      the end of each element, after the count drops it
//   An element with no nothrow assignment, or a linear one, frees a slot for a
//   moment in insert, remove, set and exchange.  Then the list counts only the
//   elements before the free slot.
//   A door ends the process when the code of an element changes the count of
//   the list while the door moves or assigns an element.  It also does so when
//   a destructor makes the count larger, because an append or an insert from a
//   destructor starts an element in the slot whose destructor still runs.  A
//   destructor can clear the list, or set, take or remove an element of it.
//   The copy of update holds no slot, so a body that ends the element through a
//   second name ends the process when the door puts the copy back.
//   A door has the check of the count only for an element whose move, end or
//   assignment can be code of the caller (MoveRunsCode, EndRunsCode and
//   AssignRunsCode of foundation/core/Owner.h).  An int, a Box of an int and a
//   sealed class such as a Ref have none.
//
// A slot past size() holds no element: no code reads it, and the destructor
// ends only the elements below size().  A list of a trivially copyable
// element is trivially copyable, so the ABI passes a small list in
// registers.  A copy of a list of any other element copies each element.  A
// move gives each element to the target and leaves the source empty.  A list
// of a linear element is linear itself, so each path of its holder consumes
// it.

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/Array.h>
#include <foundation/core/ByteMarks.h>
#include <foundation/core/Choice.h>
#include <foundation/core/CopyElement.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Full.h>
#include <foundation/core/Index.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/reflect/Instance.h>

#include <cstddef>
#include <new>
#include <type_traits>

namespace foundation::core {

template <class T, std::size_t N>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && std::is_nothrow_move_constructible_v<T>
class FixedList;

// The door of a FixedList to the raw constructors of a View (the doors of the
// owners above this header in foundation/core/Region.h), and to the lend of a
// Ref of the Region family (RegionRefDoor of the same header).  The invariant:
// a list starts the element of a slot at an append and ends it at a take or at
// its end, so its first count slots hold live elements and no other slot does.
// So the View of the first count slots holds live elements only, and a door of
// the list lends an element of such a slot with the fresh brand of its public
// call.  FixedList is the one friend, and a home owner row of
// utils/rule-table.txt keeps this definition in this header.
class FixedListSlotsDoor final : ::foundation::NoObject<FixedListSlotsDoor> {
    template <class T, std::size_t N>
        requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && std::is_nothrow_move_constructible_v<T>
    friend class FixedList;

    // The count live elements from the first slot.
    template <class T>
    [[nodiscard]] static constexpr View<T> live_slots_(T* first, std::size_t count) noexcept {
        return View<T>{first, count};
    }

    // A live element of a list, as a Ref of the brand.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return RegionRefDoor::lend_<Brand>(object);
    }
};

namespace detail {

// The slots of a FixedList: N elements, each of which starts its lifetime at
// an append and ends it at a take or at the end of the list.  For an element
// that is trivially default constructible, the union value-initializes each
// slot, so no read of a slot past the count can see an indeterminate value.
// For each other element the union starts its empty member and no element,
// so its constructor and its destructor touch no slot.  The empty member is
// the active member of the union, so a list of such an element is a constant
// expression: a static list is constant-initialized, its bytes stay zero,
// and no page of its slots is written before the first append.  An append
// starts an element of the array, and the array is then the active member.
// It is trivially copyable and trivially destructible when its element is,
// and the list then copies its bytes.  For each other element the list
// copies, moves and ends each element below its count itself.  The count of
// the list is the tag of the union: no code reads a slot at or past it.
//
// An element with a sum in it, such as a Result, makes the union the holder of
// the tag of that sum.  The union then states closed_tag{}: only the constructor
// of an element writes a byte of a slot, because no code writes the member of
// bytes.
template <class T>
concept HoldsSumTag = !std::is_trivially_default_constructible_v<T> && holds_sum_tag_v<T>;
template <class T>
using slots_mark_t_ =
    std::conditional_t<HoldsSumTag<T>, ::foundation::core::closed_tag, ::foundation::core::counted_slots>;

template <class T, std::size_t N>
union[[= ::foundation::core::counted_slots{}]][[= ::foundation::core::ends_only_its_parts{}]][[= slots_mark_t_<T>{}]]
    ListSlots {
private:
    // The active member before the first append of an element that is not
    // trivially default constructible.  It holds no value.
    struct NoElement final {};

    NoElement no_element_;
    T elements_[N];
    // The bytes of the array.  No code reads or writes them.  GCC 16 treats a
    // byte of a union as padding when the byte is padding in each member, so
    // with this member the union has no padding byte.  Then a
    // value-initialization, such as `FixedList<T, N> list{}`, writes no slot.
    // Without this member, GCC 16 clears each padding byte of each element of
    // such a list at its own store.
    unsigned char bytes_[sizeof(T) * N];

    // Only the list of the same element and capacity reaches a slot.
    friend class FixedList<T, N>;

    // The slot at position, which is below N.  A storage door: the slot is in
    // the union of the list, which only the list reaches.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T* slot(std::size_t position) noexcept {
        return &elements_[position];
    }
    [[nodiscard]] constexpr T const* slot(std::size_t position) const noexcept { return &elements_[position]; }

public:
    constexpr ListSlots() noexcept
        requires std::is_trivially_default_constructible_v<T>
        : elements_{} {}
    constexpr ListSlots() noexcept : no_element_{} {}

    constexpr ListSlots(ListSlots const&) noexcept
        requires std::is_trivially_copy_constructible_v<T>
    = default;
    constexpr ListSlots(ListSlots&&) noexcept
        requires std::is_trivially_move_constructible_v<T>
    = default;
    constexpr ListSlots& operator=(ListSlots const&) noexcept
        requires std::is_trivially_copy_assignable_v<T>
    = default;
    constexpr ListSlots& operator=(ListSlots&&) noexcept
        requires std::is_trivially_move_assignable_v<T>
    = default;

    constexpr ~ListSlots()
        requires std::is_trivially_destructible_v<T>
    = default;
    constexpr ~ListSlots() {}
};

// An element whose list copies its bytes.
template <class T>
concept BytewiseListElement = std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>;

// An element that moves as its bytes and has no end.  Its assignment can be
// its own, so the element is not trivially copyable.
template <class T>
concept ByteMovedListElement = std::is_trivially_move_constructible_v<T> && std::is_trivially_destructible_v<T>;

// An index with no element, and the count of the list that refuses it.
struct ListIndexOutside final {
    std::size_t index = 0;
    std::size_t count = 0;
};

// The fatal exit of a value door whose index has no element.
[[noreturn]] CRUCIBLE_COLD inline void report_list_index_outside_(ListIndexOutside outside) noexcept {
    fatal("a write at the index {} of a FixedList of {} elements", outside.index, outside.count);
}

// The fatal exit of a door of a list that the code of an element changed while
// the door moved or ended an element.
[[noreturn]] CRUCIBLE_COLD inline void report_list_changed_() noexcept {
    fatal("the code of an element changed a FixedList while a door of the list moved or ended its elements");
}

// The fatal exit of a scan of move_to_back_if whose predicate changed the
// count of the list through a different name.
[[noreturn]] CRUCIBLE_COLD inline void report_list_changed_by_predicate_() noexcept {
    fatal("the predicate of move_to_back_if changed the FixedList that the door scans: read the element, and change "
          "the list after the door");
}

// The fatal exit of a drain whose body, or the end of whose element, changed the
// list through a different name.
[[noreturn]] CRUCIBLE_COLD inline void report_list_changed_by_drain_() noexcept {
    fatal("the body of drain or the end of an element changed the FixedList that the door drains: collect the new "
          "elements in a second list, and append them after the door");
}

// The element that a function of a list map gives for an element of T.
template <class Fn, class T>
using mapped_element_t = ::foundation::linear::lent_result_t<Fn const&, T&&>;

// The Option that a function of a list fill gives for a position of a list of
// the capacity N.
template <class Fn, std::size_t N>
using filled_option_t = ::foundation::linear::lent_result_t<Fn const&, Index<N>>;

}  // namespace detail

// A function of map_list: it takes an element by value with no throw, and it
// gives a value that a FixedList holds.  The door calls it for each element and
// ends it with no consume, so it passes the gates of a body that a door calls
// many times as const (RepeatGates of foundation/core/DoorGates.h).
template <class Fn, class T>
concept ListMapFunction =
    ::foundation::linear::LentNothrowCall<Fn const&, T&&> && !std::is_reference_v<detail::mapped_element_t<Fn, T>>
    && OwnedElement<detail::mapped_element_t<Fn, T>>
    && std::is_nothrow_move_constructible_v<detail::mapped_element_t<Fn, T>> && RepeatGates<Fn const>;

// A function of map_list_copies: as a function of map_list, and it reaches no
// writer of a list of the type of the source and no erased object.  So no call
// of it changes the list that the door reads, and the door compares no count.
template <class Fn, class T, std::size_t N>
concept ListCopyMapFunction = detail::BytewiseListElement<T> && ListMapFunction<Fn, T> && ReachesNoErasedObject<Fn>
                           && ReachesNoWriterOf<std::remove_cvref_t<Fn>, FixedList<T, N>>;

// A function of try_map_list: as a function of map_list, but it gives a
// Result of such a value and of an error.  The error is a small value that
// copies as its bytes, such as a scoped enum, so the door keeps the first one
// and gives it.
template <class Fn, class T>
concept ListTryMapFunction =
    ::foundation::linear::LentNothrowCall<Fn const&, T&&> && detail::IsResult<detail::mapped_element_t<Fn, T>>
    && OwnedElement<detail::result_value_t<detail::mapped_element_t<Fn, T>>>
    && std::is_nothrow_move_constructible_v<detail::result_value_t<detail::mapped_element_t<Fn, T>>>
    && std::is_trivially_copyable_v<detail::result_error_t<detail::mapped_element_t<Fn, T>>> && RepeatGates<Fn const>;

// A function of fill_list: it takes a position of a list of the capacity N by
// value with no throw, and it gives an Option of a value that a FixedList of N
// elements holds.  It passes the gates of a body as a function of map_list.
template <class Fn, std::size_t N>
concept ListFillFunction =
    IndexCount<N> && ::foundation::linear::LentNothrowCall<Fn const&, Index<N>>
    && detail::IsOption<detail::filled_option_t<Fn, N>>
    && OwnedElement<detail::option_payload_t<detail::filled_option_t<Fn, N>>>
    && ViewExtent<detail::option_payload_t<detail::filled_option_t<Fn, N>>, N>
    && std::is_nothrow_move_constructible_v<detail::option_payload_t<detail::filled_option_t<Fn, N>>>
    && RepeatGates<Fn const>;

// The list maps (the definitions below).  FixedList names them as friends,
// so these declarations stand before the list.
template <class T, std::size_t N, ListMapFunction<T> Fn>
    requires DroppablePayload<T>
[[nodiscard]] constexpr FixedList<detail::mapped_element_t<Fn, T>, N> map_list(FixedList<T, N>&& list,
                                                                               Fn const& fn) noexcept;

template <class T, std::size_t N, ListTryMapFunction<T> Fn>
    requires DroppablePayload<T>
[[nodiscard]] constexpr Result<FixedList<detail::result_value_t<detail::mapped_element_t<Fn, T>>, N>,
                               detail::result_error_t<detail::mapped_element_t<Fn, T>>>
try_map_list(FixedList<T, N>&& list, Fn const& fn) noexcept;

template <class T, std::size_t N, ListCopyMapFunction<T, N> Fn>
[[nodiscard]] CRUCIBLE_INLINE constexpr FixedList<detail::mapped_element_t<Fn, T>, N>
map_list_copies(FixedList<T, N> const& list, Fn const& fn) noexcept;

// The widen of a list (the definition below).  FixedList names it as a
// friend, so this declaration stands before the list.
template <std::size_t N, class T, std::size_t M>
    requires(M <= N) && DroppablePayload<T>
[[nodiscard]] constexpr FixedList<T, N> widen_list(FixedList<T, M>&& list) noexcept;

// The fill of a list (the definition below).  FixedList names it as a friend,
// so this declaration stands before the list.
template <std::size_t N, ListFillFunction<N> Fn>
[[nodiscard]] constexpr FixedList<detail::option_payload_t<detail::filled_option_t<Fn, N>>, N>
fill_list(Fn const& fn) noexcept;

// The ordered set of the keys of N positions (foundation/core/IndexOrder.h).
// FixedList names it as a friend, and a home row of utils/rule-table.txt
// keeps its one definition in that header.
template <std::size_t N>
    requires IndexCount<N>
class IndexOrder;

template <class T, std::size_t N>
    requires OwnedElement<T> && IndexCount<N> && ViewExtent<T, N> && std::is_nothrow_move_constructible_v<T>
class [[nodiscard]][[= ::foundation::linear::linear_when<::foundation::linear::is_linear_type(^^T)>]]
                   [[= ::foundation::lifetime::no_start_over_bytes{}]][[= equal_parts{}]][[= ends_only_its_parts{}]]
    FixedList final : public RunReadVerbs<FixedList<T, N>, T, dynamic_extent, N, ReadVerbSet::all_verbs> {
    detail::ListSlots<T, N> slots_{};
    detail::IndexWord<N> count_ = 0;

    static_assert(PaddedListFits<detail::ListSlots<T, N>, 1>,
                  "FixedList<T, N> holds a list of more than padded_list_limit (63) elements with a padding bit that "
                  "GCC clears.  The member of bytes of ListSlots must fill the union, so GCC clears no bit of the "
                  "slots");

    // The first slot.  A constant evaluation reads no slot of an empty list,
    // because the union starts no element, so it forms no pointer into it.
    [[nodiscard]] constexpr T* first_() noexcept { return slots_.slot(0); }
    [[nodiscard]] constexpr T const* first_() const noexcept { return slots_.slot(0); }

    // The read verbs view, the loop, get and the iteration verbs come from the
    // base RunReadVerbs of foundation/core/Array.h, as the row of the lend
    // table names them.  The View has no fixed extent, and N bounds the Width
    // of windows and chunks.  The empty base stands first.
    using Reads = RunReadVerbs<FixedList, T, dynamic_extent, N, ReadVerbSet::all_verbs>;

    // The list maps start each element of the list that they give in its
    // slot, and they read the elements of the list that they take.
    template <class Source, std::size_t Count, ListMapFunction<Source> Fn>
        requires DroppablePayload<Source>
    friend constexpr FixedList<detail::mapped_element_t<Fn, Source>, Count> map_list(FixedList<Source, Count>&& list,
                                                                                     Fn const& fn) noexcept;
    template <class Source, std::size_t Count, ListTryMapFunction<Source> Fn>
        requires DroppablePayload<Source>
    friend constexpr Result<FixedList<detail::result_value_t<detail::mapped_element_t<Fn, Source>>, Count>,
                            detail::result_error_t<detail::mapped_element_t<Fn, Source>>>
    try_map_list(FixedList<Source, Count>&& list, Fn const& fn) noexcept;
    template <class Source, std::size_t Count, ListCopyMapFunction<Source, Count> Fn>
    friend constexpr FixedList<detail::mapped_element_t<Fn, Source>, Count>
    map_list_copies(FixedList<Source, Count> const& list, Fn const& fn) noexcept;
    // The widen starts each element of the list that it gives in its slot.
    template <std::size_t Capacity, class Element, std::size_t Count>
        requires(Count <= Capacity) && DroppablePayload<Element>
    friend constexpr FixedList<Element, Capacity> widen_list(FixedList<Element, Count>&& list) noexcept;
    // The fill starts each element of the list that it gives in its slot.
    template <std::size_t Capacity, ListFillFunction<Capacity> Fn>
    friend constexpr FixedList<detail::option_payload_t<detail::filled_option_t<Fn, Capacity>>, Capacity>
    fill_list(Fn const& fn) noexcept;
    // The ordered set starts a new key in the slot at the count of its list
    // after its bit set proves the key new, so the list has room.
    template <std::size_t Count>
        requires IndexCount<Count>
    friend class IndexOrder;

    // The View of the elements, which view() of the base gives.  A change of
    // the list ends what it borrows.  The count is at most N, and the first
    // count slots hold the elements, so the View comes through the door of the
    // base layer, with no check and no test of a null pointer.  A constant
    // evaluation of an empty list gives the empty View, because the union
    // starts no element, and the evaluation forms no pointer into it.
    // The key RunReadKey of the base opens the two reads to its verbs alone.
    [[nodiscard]] friend constexpr View<T const> read_run_(RunReadKey const& /*key*/,
                                                           FixedList const& list CRUCIBLE_LIFETIMEBOUND) noexcept {
        if consteval {
            if (list.count_ == 0) {
                return View<T const>{};
            }
        }
        return FixedListSlotsDoor::live_slots_(list.first_(), list.size());
    }
    friend void read_run_(RunReadKey const& key, FixedList const&& list) =
        delete("the run of a temporary list ends with the full expression: name the list first");

    // The first slot, which get() of the base reads with size().  A constant
    // evaluation of an empty list gives no pointer, and get then reads no
    // element, because the position is at or past the count.
    [[nodiscard]] friend constexpr T const* read_first_(RunReadKey const& /*key*/,
                                                        FixedList const& list CRUCIBLE_LIFETIMEBOUND) noexcept {
        if consteval {
            if (list.count_ == 0) {
                return nullptr;
            }
        }
        return list.first_();
    }
    friend void read_first_(RunReadKey const& key, FixedList const&& list) =
        delete("an element of a temporary list ends with the full expression: name the list first");

    // The door that ends the element in one slot: a take ends the element
    // that it moved out, and the end of the list ends each element that it
    // holds.  The element gave its value out or the list ends it, so the end
    // loses no value that the program can still use.
    [[= ::foundation::linear::drop_door{}]] static constexpr void end_slot_(T& element) noexcept { element.~T(); }

    // True when an element takes a new value by a nothrow assignment.  Then a
    // slot holds an element at each step of a value door.  An assignment over
    // a linear element drops it with no door, so a linear element ends and
    // starts in its slot.
    static constexpr bool is_assigned_in_place_ =
        std::is_nothrow_move_assignable_v<T> && !::foundation::linear::is_linear_type(^^T);

    // True when the move, the end, or one of the events of a value door can be
    // code of the caller (MoveRunsCode, EndRunsCode and AssignRunsCode of
    // foundation/core/Owner.h).  A value door assigns only an element that it
    // assigns in place, so the assignment of each other element is no event of
    // a door.  A check of the count has no code for an element with no such
    // code, also when its move or its end is not trivial, as for a Box of an
    // int.  A FixedList states no type of its code (runs_code_of): its copy
    // assignment starts each element by its copy constructor, which no event of
    // the walk reads.  So an owner of a FixedList reads it as code in each
    // event and keeps its guards: a cost, and no wrong verdict.
    static constexpr bool runs_move_code_ = MoveRunsCode<T>;
    static constexpr bool runs_end_code_ = EndRunsCode<T>;
    static constexpr bool runs_element_code_ =
        runs_move_code_ || runs_end_code_ || (is_assigned_in_place_ && AssignRunsCode<T>);

    // Ends the process when the code of an element changed the count while a
    // door of the list worked on an element.  RunsCode is true when the door
    // ran code of an element.
    template <bool RunsCode = runs_element_code_>
    constexpr void require_count_(std::size_t count) const noexcept {
        if constexpr (RunsCode) {
            if (count_ != count) [[unlikely]] {
                detail::report_list_changed_();
            }
        }
    }

    // Ends the element in the first slot after the elements that the list
    // counts.  The destructor of the element can reach the list.  An append
    // or an insert from it would start an element in the slot whose
    // destructor still runs, so the process ends when the count grew.
    constexpr void end_dropped_() noexcept {
        std::size_t const count = size();
        end_slot_(*slots_.slot(count));
        if constexpr (runs_end_code_) {
            if (count_ > count) [[unlikely]] {
                detail::report_list_changed_();
            }
        }
    }

    // Ends each element from the last.  The list stops to count an element
    // before the element ends, so the destructor of an element that reaches
    // the list finds a whole list.  Complexity: O(size()).
    constexpr void end_each_() noexcept {
        if constexpr (std::is_trivially_destructible_v<T>) {
            count_ = 0;
        } else {
            while (count_ != 0) {
                --count_;
                end_dropped_();
            }
        }
    }

    // Starts each element of this empty list as a copy of the element at the
    // same position of source.  The copy is no event of the walk of
    // foundation/core/Owner.h, so the door selects its compare by the std
    // trait.  A predicate of the copy would read the same set: a copy
    // constructor that is not trivial is written by the class or by one of its
    // parts, and the walk reads a written one as code.  Complexity:
    // O(source.size()).
    constexpr void copy_each_(FixedList const& source) noexcept {
        std::size_t const count = source.size();
        for (std::size_t position = 0; position != count; ++position) {
            ::new(static_cast<void*>(slots_.slot(position))) T(*source.slots_.slot(position));
        }
        constexpr bool runs_copy_code = !std::is_trivially_copy_constructible_v<T>;
        require_count_<runs_copy_code>(0);
        source.template require_count_<runs_copy_code>(count);
        count_ = source.count_;
    }

    // Starts each element of this empty list as a move of the element at the
    // same position of source, and ends each element of source.  Complexity:
    // O(source.size()).  A body that moves storage: the move of the list
    // that owns source gives it up.
    [[= ::foundation::linear::moves_own_storage{}]] constexpr void move_each_(FixedList& source) noexcept {
        std::size_t const count = source.size();
        for (std::size_t position = 0; position != count; ++position) {
            ::new(static_cast<void*>(slots_.slot(position))) T(static_cast<T&&>(*source.slots_.slot(position)));
        }
        require_count_<runs_move_code_>(0);
        source.template require_count_<runs_move_code_>(count);
        // The count of the loop, and no second read of the source: the compare
        // above holds the two equal where a move runs code, and no code changes
        // the source where it runs none.  With one value the compiler knows
        // that the slots below the count of this list are started.
        count_ = static_cast<detail::IndexWord<N>>(count);
        source.end_each_();
    }

    // Starts value as the element of the free slot.
    constexpr void start_slot_(std::size_t slot, T&& value) noexcept {
        ::new(static_cast<void*>(slots_.slot(slot))) T(static_cast<T&&>(value));
    }

    // The doors of an element with no assignment in place free a slot that the
    // list counts.  hide_tail_ lets the list count only the elements before the
    // slot, so the list is whole while code of the caller runs, and it gives
    // the old count.  show_tail_ restores the count.  It ends the process
    // when the code of an element changed the list, because the slots after
    // the first free one hold elements that the list does not count.
    [[nodiscard]] constexpr std::size_t hide_tail_(std::size_t slot) noexcept {
        std::size_t const count = size();
        count_ = static_cast<detail::IndexWord<N>>(slot);
        return count;
    }
    constexpr void show_tail_(std::size_t slot, std::size_t count) noexcept {
        require_count_(slot);
        count_ = static_cast<detail::IndexWord<N>>(count);
    }

    // Puts value in the place of the element of slot, and gives the old
    // element.  Code of the caller that runs is the move of an element, the
    // assignment of one, and, with no assignment, the destructor of the
    // moved-from one.  The list is whole at each of them.  A body that moves
    // storage: the caller ends the element that it gets.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] constexpr T replace_slot_(std::size_t slot,
                                                                                            T&& value) noexcept {
        if constexpr (is_assigned_in_place_) {
            std::size_t const count = size();
            T held(static_cast<T&&>(*slots_.slot(slot)));
            require_count_(count);
            *slots_.slot(slot) = static_cast<T&&>(value);
            require_count_(count);
            return held;
        } else {
            std::size_t const count = hide_tail_(slot);
            T held(static_cast<T&&>(*slots_.slot(slot)));
            end_slot_(*slots_.slot(slot));
            require_count_(slot);
            start_slot_(slot, static_cast<T&&>(value));
            show_tail_(slot, count);
            return held;
        }
    }

    // Puts value before the element of slot and moves each element from slot
    // one place up.  The list has room.  The count takes the new element
    // last.  A body that moves storage, as replace_slot_.
    [[= ::foundation::linear::moves_own_storage{}]] constexpr void open_slot_(std::size_t slot, T&& value) noexcept {
        std::size_t const count = size();
        if (slot == count) {
            start_slot_(slot, static_cast<T&&>(value));
            require_count_(count);
        } else if constexpr (is_assigned_in_place_) {
            start_slot_(count, static_cast<T&&>(*slots_.slot(count - 1)));
            require_count_(count);
            for (std::size_t later = count - 1; later != slot; --later) {
                *slots_.slot(later) = static_cast<T&&>(*slots_.slot(later - 1));
            }
            *slots_.slot(slot) = static_cast<T&&>(value);
            require_count_(count);
        } else {
            static_cast<void>(hide_tail_(slot));
            for (std::size_t later = count; later != slot; --later) {
                start_slot_(later, static_cast<T&&>(*slots_.slot(later - 1)));
                end_slot_(*slots_.slot(later - 1));
                require_count_(slot);
            }
            start_slot_(slot, static_cast<T&&>(value));
            show_tail_(slot, count);
        }
        ++count_;
    }

    // Ends the moved-from element of slot and moves each later element one
    // place down.  The list counts the last element no more before it ends.
    // A body that moves storage, as replace_slot_.
    [[= ::foundation::linear::moves_own_storage{}]] constexpr void close_slot_(std::size_t slot) noexcept {
        std::size_t const count = size();
        if constexpr (is_assigned_in_place_) {
            for (std::size_t later = slot; later + 1 != count; ++later) {
                *slots_.slot(later) = static_cast<T&&>(*slots_.slot(later + 1));
            }
            require_count_(count);
            --count_;
            end_dropped_();
        } else {
            static_cast<void>(hide_tail_(slot));
            end_slot_(*slots_.slot(slot));
            require_count_(slot);
            for (std::size_t later = slot; later + 1 != count; ++later) {
                start_slot_(later, static_cast<T&&>(*slots_.slot(later + 1)));
                end_slot_(*slots_.slot(later + 1));
                require_count_(slot);
            }
            show_tail_(slot, count - 1);
        }
    }

    // The frame of one call of update: the copy of an element, which the
    // destructor assigns to the element at the index.  It names the list and
    // no slot, so a body that ends or moves the elements of the list ends the
    // process at the index, and it writes no ended element.
    class ElementUpdate final {
        FixedList& list_;
        Index<N> index_;
        T held_;
        [[no_unique_address]] detail::LostUpdateCell<T> oracle_;

    public:
        constexpr ElementUpdate(FixedList& list, Index<N> index) noexcept
            : list_{list},
              index_{index},
              held_(*list.slots_.slot(index.raw())),
              oracle_{*list.slots_.slot(index.raw())} {
            detail::copy_entry_bytes_(oracle_, *list.slots_.slot(index.raw()));
        }
        ElementUpdate(ElementUpdate const&) = delete("the frame of update puts its copy back one time");
        ElementUpdate& operator=(ElementUpdate const&) = delete("the frame of update puts its copy back one time");
        constexpr ~ElementUpdate() {
            list_.require_element_(index_);
            T& element = *list_.slots_.slot(index_.raw());
            static constexpr Site here{};
            detail::require_unwritten_(oracle_, element, here);
            element = static_cast<T&&>(held_);
        }
        // The call of the body with the copy.  It gives the result of the body.
        template <class Body>
        constexpr auto run(Body&& body) & noexcept(::foundation::linear::LentNothrowCall<Body, T&>) {
            return ::foundation::linear::call_lent(static_cast<Body&&>(body), held_);
        }
    };

    // The index of a live element, from its address.  append passes the pointer
    // that its placement new gives.  With an index from the count, or with a
    // pointer read again from the slot, GCC 16 gives a loop of appends a store
    // with an index register (the probe aligned_bytes_two_windows of
    // test/shape/core_shapes.cpp).
    [[nodiscard]] constexpr Index<N> index_of_(T const* element) const noexcept {
        std::size_t const at = static_cast<std::size_t>(element - first_());
        [[assume(at < N)]];
        return Index<N>::check(at).expect("a live element of a list is below its capacity");
    }

    // Ends the process when index has no element (the writers).
    constexpr void require_element_(Index<N> index) const noexcept {
        if (index.raw() >= count_) [[unlikely]] {
            detail::report_list_index_outside_(detail::ListIndexOutside{.index = index.raw(), .count = count_});
        }
    }

    // True when a drain can give each element from its slot: neither the body nor
    // an element holds a name that writes a list of this type.  An erased object
    // could hide such a name.
    template <class Body>
    static constexpr bool drains_in_place_ =
        ReachesNoErasedObject<Body> && ReachesNoWriterOf<std::remove_cvref_t<Body>, FixedList>
        && ReachesNoErasedObject<T> && ReachesNoWriterOf<T, FixedList>;

    // The type through which a drain calls its body (repeat_body_t of
    // foundation/core/DoorGates.h).
    template <class Body>
    using drain_body_t_ = repeat_body_t<Body, T>;

    // Ends the process when code of a caller changed the list that a drain
    // empties.  The list counts no element in that time.
    constexpr void require_drained_() const noexcept {
        if (count_ != 0) [[unlikely]] {
            detail::report_list_changed_by_drain_();
        }
    }

    // The refusal of a value by a full list: a linear value goes back to the
    // caller, and each other value ends.
    [[nodiscard]] static constexpr Full<T> refused_(T&& value) noexcept {
        if constexpr (::foundation::linear::is_linear_type(^^T)) {
            return Full<T>{static_cast<T&&>(value)};
        } else {
            return Full<T>{};
        }
    }

public:
    using element_type = T;

    // The empty list.
    [[nodiscard]] constexpr FixedList() noexcept = default;

    [[nodiscard]] constexpr FixedList(FixedList const&) noexcept
        requires detail::BytewiseListElement<T>
    = default;
    [[nodiscard]] constexpr FixedList(FixedList const& other) noexcept
        requires(!detail::BytewiseListElement<T> && std::is_nothrow_copy_constructible_v<T>)
    {
        copy_each_(other);
    }

    [[nodiscard]] constexpr FixedList(FixedList&&) noexcept
        requires detail::BytewiseListElement<T>
    = default;
    // A move of an element that moves as its bytes and has no end, such as a
    // ViewMut, copies the bytes of the slots, and the source is then empty.
    [[nodiscard]] constexpr FixedList(FixedList&& other) noexcept
        requires(!detail::BytewiseListElement<T> && detail::ByteMovedListElement<T>)
        : slots_{static_cast<detail::ListSlots<T, N>&&>(other.slots_)}, count_{other.count_} {
        other.count_ = 0;
    }
    [[nodiscard]] constexpr FixedList(FixedList&& other) noexcept
        requires(!detail::BytewiseListElement<T> && !detail::ByteMovedListElement<T>)
    {
        move_each_(other);
    }

    constexpr FixedList& operator=(FixedList const&) noexcept
        requires detail::BytewiseListElement<T>
    = default;
    constexpr FixedList& operator=(FixedList const& other) noexcept
        requires(!detail::BytewiseListElement<T> && std::is_nothrow_copy_constructible_v<T>)
    {
        if (this != &other) {
            end_each_();
            copy_each_(other);
        }
        return *this;
    }

    constexpr FixedList& operator=(FixedList&&) noexcept
        requires detail::BytewiseListElement<T>
    = default;
    constexpr FixedList& operator=(FixedList&& other) noexcept
        requires(!detail::BytewiseListElement<T>)
    {
        if (this != &other) {
            end_each_();
            move_each_(other);
        }
        return *this;
    }

    constexpr ~FixedList()
        requires std::is_trivially_destructible_v<T>
    = default;
    constexpr ~FixedList() { end_each_(); }

    [[nodiscard]] constexpr std::size_t size() const noexcept {
        std::size_t const count = count_;
        [[assume(count <= N)]];
        return count;
    }

    // Puts value after the last element, and gives the index of the element,
    // or Full<T> when the list holds N elements.  One compare.
    [[= ::foundation::linear::adds_last_element{}]] [[nodiscard]] constexpr Result<Index<N>, Full<T>>
        append(T value) & noexcept {
        if (count_ == N) [[unlikely]] {
            return err(refused_(static_cast<T&&>(value)));
        }
        std::size_t const count = size();
        T const* const element = ::new(static_cast<void*>(slots_.slot(count_))) T(static_cast<T&&>(value));
        require_count_<runs_move_code_>(count);
        ++count_;
        return index_of_(element);
    }
    void append(T) && = delete("an append into a temporary FixedList puts a value into an object that the full "
                               "expression ends");

    // Puts value before the element at index, or after the last element when
    // index is size(), and moves each element from index one place up.  A list
    // of N elements gives Full<T>.  An index past size() ends the process.
    // Complexity: O(size() - index) moves.
    [[= ::foundation::linear::displaces_elements{}]] [[nodiscard]] constexpr Result<Unit, Full<T>>
        insert(Index<N> index, T value) & noexcept {
        if (count_ == N) [[unlikely]] {
            return err(refused_(static_cast<T&&>(value)));
        }
        if (index.raw() > count_) [[unlikely]] {
            detail::report_list_index_outside_(detail::ListIndexOutside{.index = index.raw(), .count = count_});
        }
        open_slot_(index.raw(), static_cast<T&&>(value));
        return Unit{};
    }

    // The value doors of one element (the writers): value takes the place of
    // the element at index.  set ends the old element after the slot holds the
    // new one, so the element is one that a holder can drop.  exchange gives
    // the old element back.  An index at or past size() ends the process.
    // Complexity: O(1), and the cost of the moves.
    constexpr void set(Index<N> index, T value) & noexcept
        requires DroppablePayload<T>
    {
        require_element_(index);
        static_cast<void>(replace_slot_(index.raw(), static_cast<T&&>(value)));
    }
    [[nodiscard]] constexpr T exchange(Index<N> index, T value) & noexcept {
        require_element_(index);
        return replace_slot_(index.raw(), static_cast<T&&>(value));
    }

    // The update door of one element (the writers): body gets a copy of the
    // element at index, and then the door puts the copy in the place of the
    // element.  The door gives the result of body, which borrows only from calls.  No
    // reference of the door names a slot of the list while body runs.  A
    // nested set or update of the same element loses its write, as in the
    // update door of a FixedArray (foundation/core/Array.h).  An index at or
    // past size() ends the process.  Complexity: O(1), and the cost of body,
    // of one copy and of one move.
    template <class Body>
        requires UpdatableElement<T> && LentElement<T> && is_assigned_in_place_
              && ::foundation::linear::LentCall<Body, T&> && BorrowsOnlyFromCalls<detail::body_result_t<Body, T&>>
              && ::foundation::linear::HoldsNoLinearValue<Body> && StoresNoBorrowOutside<Body>
    [[= ::foundation::linear::borrow_match{}]] constexpr auto
        update(Index<N> index, Body&& body) & noexcept(::foundation::linear::LentNothrowCall<Body, T&>) {
        ::foundation::core::admit_arm(*this, body);
        ::foundation::linear::lend_kept(body);
        require_element_(index);
        ElementUpdate frame{*this, index};
        return frame.run(static_cast<Body&&>(body));
    }
    template <class Body>
        requires LinearElementBody<Body, T>
    void update(Index<N> index, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires UpdatableElement<T> && is_assigned_in_place_ && StoringElementBody<Body, T>
    void update(Index<N> index, Body&& body) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
        requires(!UpdatableElement<T> || !is_assigned_in_place_)
                 && ::foundation::linear::LentCall<Body, T&> && ::foundation::linear::HoldsNoLinearValue<Body>
    void update(Index<N> index, Body&& body) & = delete(
        "update gives the body a copy of the element and assigns the copy back, so the element copies and assigns with "
        "no throw: take an element that does not with exchange");

    // Moves the element at index out and moves each later element one place
    // down, or gives no value at or past size().  Complexity:
    // O(size() - index) moves.
    [[= ::foundation::linear::displaces_elements{}]] [[nodiscard]] constexpr Option<T>
        remove(Index<N> index) & noexcept {
        if (index.raw() >= count_) {
            return Option<T>{none};
        }
        std::size_t const count = size();
        Option<T> result = Option<T>::some(static_cast<T&&>(*slots_.slot(index.raw())));
        require_count_<runs_move_code_>(count);
        close_slot_(index.raw());
        return result;
    }

    // Moves the last element out, or gives no value for an empty list.  One
    // compare.
    [[= ::foundation::linear::displaces_elements{}]][[= ::foundation::linear::takes_last_element{}]]
        [[nodiscard]] constexpr Option<T>
            take_last() & noexcept {
        if (count_ == 0) {
            return Option<T>{none};
        }
        // The short arm calls no end of the moved-from element, so it takes only
        // an element whose end does nothing.  Its move runs after the count drops
        // the element, so it runs no code of the caller.
        if constexpr (runs_move_code_ || !std::is_trivially_destructible_v<T>) {
            std::size_t const count = size();
            Option<T> result = Option<T>::some(static_cast<T&&>(*slots_.slot(count - 1)));
            require_count_<runs_move_code_>(count);
            --count_;
            end_dropped_();
            return result;
        } else {
            --count_;
            return Option<T>::some(static_cast<T&&>(*slots_.slot(count_)));
        }
    }

    // Moves the first element that accepts takes to the back of the list,
    // after each other element, and gives the element in its new place, or no
    // value when accepts takes no element.  Each element after it moves one
    // place down, so the other elements keep their order, as in a list of the
    // order of use.  The result is an Option of a Ref of a const element with
    // the fresh brand of the call, as get() gives.  The moved element is the
    // last live one, so the door lends it through the door of the list, and it
    // tests no Option of its own.  The pack refuses each explicit argument, so
    // no caller names the brand.  accepts is code of the caller, which can
    // reach the list through a different name, so the door compares the count
    // after each call, as a value door does.  accepts keeps no borrow for its
    // next call (RepeatGates of foundation/core/DoorGates.h).  Complexity:
    // O(size()) calls of accepts, and O(size()) moves.
    template <class... Refused, class Accepts, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires(sizeof...(Refused) == 0)
             && ::foundation::linear::LentNothrowCallTo<bool, Accepts const&, T const&> && RepeatGates<Accepts const>
    [[nodiscard]] constexpr Option<Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>>
    move_to_back_if(Accepts const& accepts) & noexcept {
        std::size_t const count = size();
        for (std::size_t position = 0; position != count; ++position) {
            bool const is_accepted =
                ::foundation::linear::call_lent(accepts, static_cast<T const&>(*slots_.slot(position)));
            if (count_ != count) [[unlikely]] {
                detail::report_list_changed_by_predicate_();
            }
            if (is_accepted) {
                T held(static_cast<T&&>(*slots_.slot(position)));
                require_count_<runs_move_code_>(count);
                close_slot_(position);
                start_slot_(count - 1, static_cast<T&&>(held));
                require_count_<runs_move_code_>(count - 1);
                ++count_;
                T const& moved = *slots_.slot(count - 1);
                return Option<Ref<T const, Fresh>>::some(FixedListSlotsDoor::lend_<Fresh>(moved));
            }
        }
        return none;
    }
    template <class Accepts>
    void move_to_back_if(Accepts const& accepts) && =
        delete("a Ref into a temporary FixedList dangles at the end of the full expression: name the list first");

    // Gives each element to body by value, from the first to the last, and ends
    // the list.  body gets each element: the door reads no result of body, so
    // body does not end the drain early.  Only an element that a holder can drop
    // has drain(): a body that takes the element by reference would drop a
    // linear value.  The door ends each element, so a body that takes it by
    // reference stores no borrow outside the call and keeps none for its next call
    // (drain_body_t_).  A body that takes it by value can move an element with a borrow
    // into a second list, so the door asks no capture of such a body.
    //
    // No other name has an element while body runs.  When neither body nor an
    // element holds a name that writes a list of this type (drains_in_place_),
    // the list counts no element from the start, and each element goes to body
    // from its slot and then ends there.  Each other list first moves into the
    // frame of the door, at the cost of one more move for each element, and body
    // can then write the list that its caller names.
    //
    // A type does not show a list in static storage, and the quarantine plugin
    // refuses a pair there (foundation/core/Paired.h) but not a drain of a list.  So
    // the door compares the count after each call of body and after the end of an
    // element that runs code, and a change ends the process.  Only a refusal of
    // the plugin can take the place of that compare.
    // Complexity: O(size()) moves and calls of body.
    template <class Body>
        requires DroppablePayload<T> && ::foundation::linear::LentNothrowCallTo<void, Body&, T>
              && ::foundation::linear::HoldsNoLinearValue<Body> && LentArmStoresNoBorrow<drain_body_t_<Body>&, T>
    CRUCIBLE_INLINE constexpr void drain(Body&& body) && noexcept {
        drain_body_t_<Body>& take_element = body;
        if constexpr (drains_in_place_<Body>) {
            std::size_t const count = size();
            count_ = 0;
            for (std::size_t position = 0; position != count; ++position) {
                static_cast<void>(
                    ::foundation::linear::call_lent(take_element, static_cast<T&&>(*slots_.slot(position))));
                require_drained_();
                end_slot_(*slots_.slot(position));
                if constexpr (EndRunsCode<T>) {
                    require_drained_();
                }
            }
        } else {
            FixedList held{static_cast<FixedList&&>(*this)};
            // The move of elements that copy as their bytes leaves the count.
            count_ = 0;
            for (std::size_t position = 0; position != held.count_; ++position) {
                static_cast<void>(
                    ::foundation::linear::call_lent(take_element, static_cast<T&&>(*held.slots_.slot(position))));
            }
        }
    }
    template <class Body>
        requires(!::foundation::linear::HoldsNoLinearValue<Body>)
    void drain(Body&& body) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires DroppablePayload<T> && ::foundation::linear::LentNothrowCallTo<void, Body&, T>
                  && ::foundation::linear::HoldsNoLinearValue<Body> && (!LentArmStoresNoBorrow<drain_body_t_<Body>&, T>)
    void drain(Body&& body) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
    void drain(Body&& body) & = delete("drain gives each element away and ends the list: drain std::move(list)");

    // The end of an empty list that the caller gives up: the process ends
    // with the reason when the list still holds an element.  A list of a
    // linear element ends here after the caller gives each element to its
    // consumer, as an empty Option ends at expect_none.  One compare.
    constexpr void expect_empty(Fmt<> why) && noexcept {
        if (count_ != 0) [[unlikely]] {
            fatal(why);
        }
    }

    // Ends each element.  Only an element that a holder can drop has clear():
    // the end of a linear element would lose what it proves.  The annotation
    // empties_holder says that no element stays, so a holder of a borrow keeps
    // no loan past it, and displaces_elements says that a View of the elements
    // ends.  Complexity: O(size()).
    [[= ::foundation::linear::empties_holder{}]][[= ::foundation::linear::displaces_elements{}]] constexpr void
        clear() & noexcept
        requires DroppablePayload<T>
    {
        end_each_();
    }

    // The run of the elements for the frame door with_mut: a View that writes
    // them.  The key of a frame keeps each caller outside the base out, so
    // only a frame door gives a View that writes the elements of a list.
    [[nodiscard]] friend constexpr View<T> frame_run_(detail::FrameKey const& /*key*/, FixedList& list) noexcept {
        if consteval {
            if (list.count_ == 0) {
                return View<T>{};
            }
        }
        return FixedListSlotsDoor::live_slots_(list.first_(), list.size());
    }

    // The lend of the run to the free frame door with_mut of
    // foundation/core/Array.h (MovedFrameOwner): lend gets the run of
    // frame_run_, and the list lives in the frame of the door while lend runs.
    template <class Lend>
    friend constexpr decltype(auto) lend_frame_run_(detail::FrameKey const& key, FixedList& list,
                                                    Lend&& lend) noexcept {
        return ::foundation::linear::call_lent(static_cast<Lend&&>(lend), frame_run_(key, list));
    }

    // Two lists are equal when they hold the same count of elements, and each
    // element equals the element at the same position of the other.  They
    // order as the first pair of elements that differ, or as their counts
    // when one is a prefix of the other.  equal and order of the Protocol
    // family compare the elements.
    [[nodiscard]] friend constexpr bool operator==(FixedList const& left, FixedList const& right) noexcept
        requires Equatable<T>
    {
        return ::foundation::core::equal(left.view(), right.view());
    }
    [[nodiscard]] friend constexpr std::strong_ordering operator<=>(FixedList const& left,
                                                                    FixedList const& right) noexcept
        requires Orderable<T>
    {
        return ::foundation::core::order(left.view(), right.view());
    }
};

// Each element of list through fn, in order, into a new list of the same
// capacity.  The list moves into the door, as for drain, so fn reaches no
// element of it through a different name, and the door ends the list.  Each
// element gives one element of the result, so the count of the result is the
// count of list, at most N, and the door gives the list with no Option and no
// check.  Complexity: O(list.size()) calls of fn and moves.
template <class T, std::size_t N, ListMapFunction<T> Fn>
    requires DroppablePayload<T>
constexpr FixedList<detail::mapped_element_t<Fn, T>, N> map_list(FixedList<T, N>&& list, Fn const& fn) noexcept {
    using Mapped = detail::mapped_element_t<Fn, T>;
    FixedList<Mapped, N> mapped{};
    static_cast<FixedList<T, N>&&>(list).drain([&mapped, &fn](T element) noexcept {
        mapped.start_slot_(mapped.size(), ::foundation::linear::call_lent(fn, static_cast<T&&>(element)));
        ++mapped.count_;
    });
    return mapped;
}

// Each element of list through fn, in order, into a new list of the same
// capacity, as map_list, when fn gives a Result.  The first error ends the
// map and is the result, and the door ends the elements of list that fn did
// not take.  Complexity: O(list.size()) calls of fn and moves.
template <class T, std::size_t N, ListTryMapFunction<T> Fn>
    requires DroppablePayload<T>
constexpr Result<FixedList<detail::result_value_t<detail::mapped_element_t<Fn, T>>, N>,
                 detail::result_error_t<detail::mapped_element_t<Fn, T>>>
try_map_list(FixedList<T, N>&& list, Fn const& fn) noexcept {
    using Mapped = detail::result_value_t<detail::mapped_element_t<Fn, T>>;
    using Error = detail::result_error_t<detail::mapped_element_t<Fn, T>>;
    FixedList<Mapped, N> mapped{};
    Option<Error> refusal{};
    // drain gives each element, and after the first error the element ends
    // with no call of fn.
    static_cast<FixedList<T, N>&&>(list).drain([&mapped, &refusal, &fn](T element) noexcept {
        if (refusal.is_some()) return;
        ::foundation::linear::call_lent(fn, static_cast<T&&>(element))
            .match(
                [&mapped](Mapped value) noexcept {
                    mapped.start_slot_(mapped.size(), static_cast<Mapped&&>(value));
                    ++mapped.count_;
                },
                [&refusal](Error error) noexcept { refusal.fill(error); });
    });
    for (Error const& error : refusal) {
        return err(error);
    }
    return static_cast<FixedList<Mapped, N>&&>(mapped);
}

// A copy of each element of list through fn, in order, into a new list of the
// same capacity.  The list stays with the caller, and the door moves no
// element.  fn changes no list of this type (ListCopyMapFunction), so the door
// reads the count one time, and the result has that count, with no Option and no
// check.  Complexity: O(list.size()) calls of fn.
template <class T, std::size_t N, ListCopyMapFunction<T, N> Fn>
CRUCIBLE_INLINE constexpr FixedList<detail::mapped_element_t<Fn, T>, N> map_list_copies(FixedList<T, N> const& list,
                                                                                        Fn const& fn) noexcept {
    FixedList<detail::mapped_element_t<Fn, T>, N> mapped{};
    detail::IndexWord<N> const count = list.count_;
    // The count is at most N, as for size().
    [[assume(count <= N)]];
    for (std::size_t position = 0; position != count; ++position) {
        mapped.start_slot_(position, ::foundation::linear::call_lent(fn, T(list.first_()[position])));
    }
    mapped.count_ = count;
    return mapped;
}

// A list whose elements do not copy as their bytes, and a function that can
// change the list that the door reads, bind to these overloads, so each refusal
// gives its reason.
template <class T, std::size_t N, class Fn>
    requires(!detail::BytewiseListElement<T>)
void map_list_copies(FixedList<T, N> const& list, Fn const& fn) =
    delete("map_list_copies gives fn a copy of each element, so the element copies as its bytes: give std::move(list) "
           "to map_list");
template <class T, std::size_t N, ListMapFunction<T> Fn>
    requires detail::BytewiseListElement<T> && (!ListCopyMapFunction<Fn, T, N>)
void map_list_copies(FixedList<T, N> const& list, Fn const& fn) =
    delete("fn of map_list_copies reaches a list of the type of the source for a write, or an erased object, so a call "
           "could change the list that the door reads: give std::move(list) to map_list, or keep the results of fn");

// Each element of list, in order, into a new list of the capacity N.  The
// count of list is at most M, and M is at most N, so each element fits, and
// the door gives the list with no Option and no check.  The list moves into
// the door, as for map_list, and the door ends it.  Complexity:
// O(list.size()) moves.
template <std::size_t N, class T, std::size_t M>
    requires(M <= N) && DroppablePayload<T>
constexpr FixedList<T, N> widen_list(FixedList<T, M>&& list) noexcept {
    FixedList<T, N> widened{};
    static_cast<FixedList<T, M>&&>(list).drain([&widened](T element) noexcept {
        widened.start_slot_(widened.size(), static_cast<T&&>(element));
        ++widened.count_;
    });
    return widened;
}

// The value of fn for each position of IndexRange<N> whose Option holds one,
// in the order of the positions, into a new list of the capacity N.  fn gives
// one Option for each of the N positions, so the list takes at most N values,
// and the door gives the list with no Option and no check.  A position whose
// Option holds no value gives no element.  Complexity: N calls of fn, and at
// most N moves.
template <std::size_t N, ListFillFunction<N> Fn>
constexpr FixedList<detail::option_payload_t<detail::filled_option_t<Fn, N>>, N> fill_list(Fn const& fn) noexcept {
    using Filled = detail::option_payload_t<detail::filled_option_t<Fn, N>>;
    FixedList<Filled, N> filled{};
    for (Index<N> const position : IndexRange<N>{}) {
        ::foundation::linear::call_lent(fn, position)
            .match(
                [&filled](Filled value) noexcept {
                    filled.start_slot_(filled.size(), static_cast<Filled&&>(value));
                    ++filled.count_;
                },
                [] noexcept {});
    }
    return filled;
}

// A function that gives no Option for a position binds to this overload, so
// the refusal gives its reason.
template <std::size_t N, class Fn>
    requires IndexCount<N> && ::foundation::linear::LentNothrowCall<Fn const&, Index<N>>
              && (!detail::IsOption<detail::filled_option_t<Fn, N>>)
void fill_list(Fn const& fn) =
    delete("fill_list takes a function that gives an Option for each position of the list: give none for a position "
           "with no element");

// A list of a larger capacity can hold more elements than the new list, so a
// smaller N binds to this overload, and the refusal gives its reason.
template <std::size_t N, class T, std::size_t M>
    requires(M > N)
void widen_list(FixedList<T, M>&& list) =
    delete("widen_list gives a list of a capacity at least the capacity of the list: a smaller capacity can hold "
           "fewer elements than the list, so take the elements with drain and refuse each one past the capacity");

// A named list binds to these overloads, so the refusal gives its reason.
template <class T, std::size_t N, ListMapFunction<T> Fn>
    requires DroppablePayload<T>
void map_list(FixedList<T, N> const& list, Fn const& fn) =
    delete("map_list takes the list by move, so fn reaches no element of it through a different name: give "
           "std::move(list), or a copy of the list");
template <class T, std::size_t N, ListTryMapFunction<T> Fn>
    requires DroppablePayload<T>
void try_map_list(FixedList<T, N> const& list, Fn const& fn) =
    delete("try_map_list takes the list by move, so fn reaches no element of it through a different name: give "
           "std::move(list), or a copy of the list");
template <std::size_t N, class T, std::size_t M>
    requires(M <= N) && DroppablePayload<T>
void widen_list(FixedList<T, M> const& list) =
    delete("widen_list takes the list by move, as map_list does: give std::move(list), or a copy of the list");

}  // namespace foundation::core
