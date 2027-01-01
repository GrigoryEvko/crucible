// The compile-time checks of foundation/core/List.h.

#include <foundation/core/List.h>

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::list_checks {

// An element whose copy and move are user-provided, so the list copies and
// moves each element itself.  A move leaves -1 in the source.
struct Owner final {
    int value = 0;
    constexpr Owner() noexcept = default;
    constexpr explicit Owner(int from) noexcept : value{from} {}
    constexpr Owner(Owner const& other) noexcept : value{other.value} {}
    constexpr Owner(Owner&& other) noexcept : value{other.value} { other.value = -1; }
    constexpr Owner& operator=(Owner const& other) noexcept {
        value = other.value;
        return *this;
    }
    constexpr Owner& operator=(Owner&& other) noexcept {
        value = other.value;
        other.value = -1;
        return *this;
    }
    constexpr ~Owner() {}
};

// A linear element: it moves, it does not copy, and the seal makes its
// assignment user-provided, so it is not trivially copyable, and it refuses
// a lifetime start over bytes.
struct[[= ::foundation::linear::linear{}]] LinearToken final {
    int id = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    constexpr explicit LinearToken(int from) noexcept : id{from} {}
    constexpr LinearToken(LinearToken&& other) noexcept : id{other.id} {}
    constexpr LinearToken& operator=(LinearToken&& other) noexcept {
        id = other.id;
        return *this;
    }
    LinearToken(LinearToken const&) = delete;
};

// A list of a trivially copyable element holds its slots and its count, and
// copies its bytes.  A list of each other element copies each element.
static_assert(sizeof(FixedList<std::uint32_t, 4>) == 5 * sizeof(std::uint32_t));
static_assert(std::is_trivially_copyable_v<FixedList<std::uint64_t, 3>>);
static_assert(std::is_trivially_destructible_v<FixedList<int, 8>>);
static_assert(!std::is_trivially_copyable_v<FixedList<Owner, 2>>);
static_assert(std::is_nothrow_copy_constructible_v<FixedList<Owner, 2>>);
static_assert(std::is_nothrow_move_constructible_v<FixedList<Owner, 2>>);

// A list of a linear element is linear, it has no clear() and no copy, and
// its Full holds the value.  The Full of each other element is empty.
static_assert(::foundation::linear::is_linear_v<FixedList<LinearToken, 2>>);
static_assert(!::foundation::linear::is_linear_v<FixedList<int, 2>>);
static_assert(!std::is_copy_constructible_v<FixedList<LinearToken, 2>>);
static_assert(::foundation::linear::is_linear_v<Full<LinearToken>>);
static_assert(std::is_empty_v<Full<int>> && std::is_trivially_copyable_v<Full<int>>);

// The slots of an element with a sum in it hold the tag of the sum, so they
// state closed_tag.  The slots of each other element do not.
template <class T>
constexpr bool states_closed_tag_ = ::foundation::reflect::carries_annotation(^^ListSlots<T, 2>, ^^closed_tag);
struct HoldsOption final {
    Option<int> maybe{};
};
enum class Fault : std::uint8_t {
    late
};
static_assert(states_closed_tag_<Option<int>> && states_closed_tag_<Result<LinearToken, Fault>>);
static_assert(states_closed_tag_<HoldsOption> && states_closed_tag_<Option<LinearToken>>);
static_assert(!states_closed_tag_<int> && !states_closed_tag_<Owner> && !states_closed_tag_<LinearToken>);

template <class List>
concept Clears = requires(List& list) { list.clear(); };
static_assert(Clears<FixedList<int, 2>> && !Clears<FixedList<LinearToken, 2>>);

// A list lends its elements only for a read: view(), the loop, get() and the
// iteration verbs give const elements, also on a list that is not const.
static_assert(std::is_same_v<decltype(std::declval<FixedList<int, 4>&>().view()), View<int const>>);
static_assert(std::is_same_v<decltype(std::declval<FixedList<int, 4>&>().begin()), ViewCursor<int const>>);
static_assert(std::is_same_v<decltype(*std::declval<FixedList<int, 4>&>().get(0).expect("")), int const&>);
static_assert(std::is_same_v<decltype(*std::declval<FixedList<int, 4>&>().reverse().begin()), int const&>);
static_assert(std::is_same_v<decltype(std::declval<FixedList<int, 4>&>().append(1)), Result<Index<4>, Full<int>>>);

// A linear element has no set, because set ends the old element, and it has
// exchange.  An element that does not copy has no update.
template <class List>
concept Sets = requires(List& list, Index<2> index, typename List::element_type value) {
    list.set(index, static_cast<typename List::element_type&&>(value));
};
template <class List>
concept Exchanges = requires(List& list, Index<2> index, typename List::element_type value) {
    static_cast<void>(list.exchange(index, static_cast<typename List::element_type&&>(value)));
};
template <class List>
concept Updates = requires(List& list, Index<2> index) { list.update(index, [](auto&) noexcept {}); };
static_assert(Sets<FixedList<int, 2>> && Sets<FixedList<Owner, 2>> && !Sets<FixedList<LinearToken, 2>>);
static_assert(Exchanges<FixedList<int, 2>> && Exchanges<FixedList<LinearToken, 2>>);
static_assert(Updates<FixedList<int, 2>> && !Updates<FixedList<LinearToken, 2>>);

// An append, a take, a view and a loop of a temporary list are refused.  A
// list has no subscript, no data() and no indices().  The verb that adds at
// the end is append: a list has no push.
template <class List>
concept AppendsToTemporary = requires { std::declval<List>().append(std::declval<typename List::element_type>()); };
template <class List>
concept HasPush = requires(List& list) { list.push(std::declval<typename List::element_type>()); };
template <class List>
concept TakesFromTemporary = requires { std::declval<List>().take_last(); };
template <class List>
concept ViewsTemporary = requires { std::declval<List>().view(); };
template <class List>
concept HasSubscript = requires(List& list) { list[0]; };
template <class List>
concept HasIndices = requires(List& list) { list.indices(); };
static_assert(!AppendsToTemporary<FixedList<int, 2>> && !TakesFromTemporary<FixedList<int, 2>>);
static_assert(!HasPush<FixedList<int, 2>>);
static_assert(!ViewsTemporary<FixedList<int, 2>> && !ViewsTemporary<FixedList<int, 2> const>);
static_assert(!HasSubscript<FixedList<int, 2>> && !HasIndices<FixedList<int, 2>>);

// Append, get, take and clear in a constant evaluation.  An append into a
// full list gives Full, and each read below the count sees the appended
// value.
[[nodiscard]] consteval int append_take_get() noexcept {
    FixedList<int, 3> list;
    int total = *list.get(list.append(1).expect("the list has room").raw()).expect("the list holds an element");
    static_cast<void>(list.append(2).expect("the list has room"));
    static_cast<void>(list.append(3).expect("the list has room"));
    bool const is_refused = list.append(4).is_err();
    total += *list.get(1).expect("1 is below the count");
    total += list.take_last().expect("the list holds an element");
    total += static_cast<int>(list.size());
    for (int const element : list) {
        total += element;
    }
    list.clear();
    bool const is_empty = list.size() == 0 && list.get(0).is_none() && list.take_last().is_none();
    return is_refused && is_empty ? total : -1;
}
static_assert(append_take_get() == 1 + 2 + 3 + 2 + (1 + 2));

// clear() ends each element, also an element with an end and a View, so the
// size is zero after it and no element stays to take.  The annotation
// empties_holder of clear() states that, and the kind stale-borrow of the
// rule view-escape trusts it.
[[nodiscard]] consteval bool clear_ends_each_element() noexcept {
    FixedList<Owner, 2> owners;
    static_cast<void>(owners.append(Owner{1}).expect("the list has room"));
    static_cast<void>(owners.append(Owner{2}).expect("the list has room"));
    owners.clear();
    FixedList<int, 2> source;
    static_cast<void>(source.append(3).expect("the list has room"));
    FixedList<View<int const>, 2> views;
    views.insert(index<0>(), std::as_const(source).view()).expect("the list has room");
    views.clear();
    return owners.size() == 0 && owners.take_last().is_none() && views.size() == 0 && views.take_last().is_none();
}
static_assert(clear_ends_each_element());

// True when the first member of a FixedList with the name carries ANNOTATION, one of
// the annotations that the kind stale-borrow of the rule view-escape trusts.
template <class Name>
[[nodiscard]] consteval bool door_carries(Name const& name, std::meta::info annotation) {
    std::meta::info const door =
        reflect::member_named_in(^^FixedList<int, 2>, std::meta::access_context::current(), name);
    return reflect::carries_annotation(door, annotation);
}
template <class Name>
[[nodiscard]] consteval bool displaces_an_element(Name const& name) {
    return door_carries(name, ^^::foundation::linear::displaces_elements);
}

// The doors that end an element or move one say so.  append() and set() move none.
static_assert(displaces_an_element("insert") && displaces_an_element("remove"));
static_assert(displaces_an_element("take_last") && displaces_an_element("clear"));
static_assert(!displaces_an_element("append") && !displaces_an_element("set"));

// Only append() puts an element after the last one on each call that has room, and only
// take_last() gives that element out.  insert() takes an index, so it is no such door.
static_assert(door_carries("append", ^^::foundation::linear::adds_last_element));
static_assert(door_carries("take_last", ^^::foundation::linear::takes_last_element));
static_assert(!door_carries("insert", ^^::foundation::linear::adds_last_element));
static_assert(!door_carries("remove", ^^::foundation::linear::takes_last_element));

// The value doors in a constant evaluation, for an element with a
// user-provided end.  Each digit of the result is one element.
[[nodiscard]] consteval int insert_set_exchange_update_remove() noexcept {
    FixedList<Owner, 4> list;
    list.insert(index<0>(), Owner{3}).expect("the list has room");
    list.insert(index<0>(), Owner{1}).expect("the list has room");
    list.insert(index<1>(), Owner{2}).expect("the list has room");
    list.insert(index<3>(), Owner{4}).expect("the list has room");
    bool const is_refused = list.insert(index<0>(), Owner{9}).is_err();
    list.set(index<0>(), Owner{5});
    int const old = list.exchange(index<1>(), Owner{6}).value;
    list.update(index<2>(), [](Owner& element) noexcept { element.value += 4; });
    int const removed = list.remove(index<1>()).expect("the list holds an element").value;
    bool const is_past = list.remove(index<3>()).is_none();
    int digits = 0;
    for (Owner const& element : list) {
        digits = digits * 10 + element.value;
    }
    return is_refused && is_past ? digits * 100 + old * 10 + removed : -1;
}
static_assert(insert_set_exchange_update_remove() == 57426);

// The size of the frame of the update door of a list (the private class
// ElementUpdate), found through the reflection.  Complexity: linear in the
// members of the list, at compile time only.
template <class List>
[[nodiscard]] consteval std::size_t update_frame_size() {
    return std::meta::size_of(
        ::foundation::reflect::member_named_in(^^List, std::meta::access_context::unchecked(), "ElementUpdate"));
}

// The frame holds a reference to the list, the index and a copy of the
// element.  With the test oracles, the frame of a trivially copyable element
// also holds the bytes of the element at the start of the call.  Each other
// frame holds no byte of the oracle, in each build.
inline constexpr std::size_t update_oracle_bytes = ::foundation::has_test_oracles ? sizeof(std::uint64_t) : 0;
static_assert(update_frame_size<FixedList<std::uint64_t, 8>>() == 3 * sizeof(void*) + update_oracle_bytes);
static_assert(update_frame_size<FixedList<int, 8>>() == (::foundation::has_test_oracles ? 3 : 2) * sizeof(void*));
static_assert(update_frame_size<FixedList<Owner, 8>>() == 2 * sizeof(void*));

// The free frame door of foundation/core/Array.h takes a FixedList by move:
// the list states the friend lend_frame_run_ (MovedFrameOwner).  A const list
// lends no run.  A list holds its slots in place, so a copy of it copies its
// run and gives no second owner of the run (OwnsLentRun).
static_assert(MovedFrameOwner<FixedList<int, 8>> && !MovedFrameOwner<FixedList<int, 8> const>);
static_assert(std::is_copy_constructible_v<FixedList<int, 8>> && OwnsLentRun<FixedList<int, 8>>);

// The copy of a list of an element with a user-provided copy copies each
// element, and the move gives each element to the target and leaves the
// source empty.
[[nodiscard]] consteval int copy_and_move_each_element() noexcept {
    FixedList<Owner, 3> source;
    static_cast<void>(source.append(Owner{1}).expect("the list has room"));
    static_cast<void>(source.append(Owner{2}).expect("the list has room"));
    FixedList<Owner, 3> const copied{source};
    FixedList<Owner, 3> const moved{std::move(source)};
    int total = 0;
    for (Owner const& element : copied) {
        total += element.value;
    }
    for (Owner const& element : moved) {
        total += element.value * 10;
    }
    return total + static_cast<int>(copied.size() + moved.size());
}
static_assert(copy_and_move_each_element() == 3 + 30 + 4);

// Two lists order as the first pair of elements that differ, and a prefix
// orders first.  A double element orders by the totalOrder of IEEE 754, so
// -0.0 orders before +0.0, and the two lists are not equal.
[[nodiscard]] consteval bool orders_by_elements() noexcept {
    FixedList<double, 3> prefix;
    static_cast<void>(prefix.append(1.0).expect("the list has room"));
    FixedList<double, 3> longer;
    static_cast<void>(longer.append(1.0).expect("the list has room"));
    static_cast<void>(longer.append(2.0).expect("the list has room"));
    FixedList<double, 3> smaller_first;
    static_cast<void>(smaller_first.append(0.5).expect("the list has room"));
    static_cast<void>(smaller_first.append(9.0).expect("the list has room"));
    FixedList<double, 3> negative_zero;
    static_cast<void>(negative_zero.append(-0.0).expect("the list has room"));
    FixedList<double, 3> positive_zero;
    static_cast<void>(positive_zero.append(0.0).expect("the list has room"));
    return prefix < longer && longer > prefix && smaller_first < prefix && negative_zero < positive_zero
        && negative_zero != positive_zero;
}
static_assert(orders_by_elements());

// An element with an equality and no order gives a list with an equality
// and no order.
struct EqualOnly final {
    int value = 0;
    [[nodiscard]] constexpr bool operator==(EqualOnly const&) const noexcept = default;
};
template <class List>
concept OrdersLists = requires(List const& list) { list <=> list; };
template <class List>
concept EqualsLists = requires(List const& list) { list == list; };
static_assert(OrdersLists<FixedList<int, 2>> && EqualsLists<FixedList<int, 2>>);
static_assert(EqualsLists<FixedList<EqualOnly, 2>> && !OrdersLists<FixedList<EqualOnly, 2>>);

// A list of an element that is not trivially default constructible is a
// constant expression: the empty member of its slots is active, so a static
// list is constant-initialized, its bytes stay zero, and no constructor
// writes a page of its slots.  A constexpr variable asks for the same
// constant initialization as constinit, and for a constant end.  The two
// statics of crucible/SchemaTable.h are constinit lists of such an element.
inline constexpr FixedList<Owner, 4> kConstantListOfOwners{};
static_assert(kConstantListOfOwners.size() == 0);
static_assert(!std::is_trivially_default_constructible_v<Owner>);

// A constant evaluation appends into a list that starts with the empty member
// active, and reads each element.
[[nodiscard]] consteval int append_after_the_empty_member() noexcept {
    FixedList<Owner, 2> list{};
    static_cast<void>(list.append(Owner{5}).expect("the list has room"));
    static_cast<void>(list.append(Owner{6}).expect("the list has room"));
    int total = 0;
    for (Owner const& element : list) {
        total += element.value;
    }
    return total + static_cast<int>(list.take_last().expect("the list holds an element").value);
}
static_assert(append_after_the_empty_member() == 5 + 6 + 6);

// The drain ends the list that it holds, so its gate (LentArmStoresNoBorrow of
// foundation/core/Choice.h) refuses a body that takes an element by reference
// and can store a borrow outside the call, such as a body with a reference to
// an Option of a View.  It admits the same body with a reference to a count,
// and a body that takes the element by value gets a copy.  The fixture
// neg_core_fixed_list_drain_keeps_an_element shows the refusal of the door.
template <class Kept>
struct KeepsElementByReference final {
    Kept& kept;
    void operator()(Owner const& /*element*/) const noexcept {}
};
template <class Kept>
struct KeepsElementByValue final {
    Kept& kept;
    void operator()(Owner /*element*/) const noexcept {}
};
static_assert(!LentArmStoresNoBorrow<KeepsElementByReference<Option<View<int const>>>, Owner>);
static_assert(LentArmStoresNoBorrow<KeepsElementByReference<int>, Owner>
              && LentArmStoresNoBorrow<KeepsElementByValue<Option<View<int const>>>, Owner>);

// move_to_back_if moves the element that its predicate takes behind each other
// element, and the others keep their order.  It gives the moved element, and
// no value when the predicate takes none, in a constant evaluation too.  Each
// digit of the result is one element, in order.
[[nodiscard]] consteval int move_to_back_keeps_the_order() noexcept {
    FixedList<Owner, 4> list;
    for (int value = 1; value <= 4; ++value) {
        static_cast<void>(list.append(Owner{value}).expect("the list has room"));
    }
    int const moved = list.move_to_back_if([](Owner const& element) noexcept { return element.value == 2; })
                          .expect("2 is in it")
                          ->value;
    bool const is_missed =
        list.move_to_back_if([](Owner const& element) noexcept { return element.value == 9; }).is_none();
    int digits = 0;
    for (Owner const& element : list) {
        digits = digits * 10 + element.value;
    }
    return is_missed ? digits * 10 + moved : -1;
}
static_assert(move_to_back_keeps_the_order() == 13422);

// The door gives a Ref of a const element.  The fixture
// neg_core_fixed_list_move_to_back_of_temporary shows the refusal of a
// temporary list.
static_assert(std::is_same_v<decltype(*std::declval<FixedList<int, 2>&>()
                                           .move_to_back_if([](int const&) noexcept { return true; })
                                           .expect("")),
                             int const&>);

// Each call gives the fresh brand of that call, as get() does, so the Refs of
// two calls have two types.  The pack refuses an explicit argument, so no
// caller names the brand.
static_assert(!std::is_same_v<
              decltype(std::declval<FixedList<int, 2>&>().move_to_back_if([](int const&) noexcept { return true; })),
              decltype(std::declval<FixedList<int, 2>&>().move_to_back_if([](int const&) noexcept { return true; }))>);
template <class List>
concept TakesNamedBrand =
    requires(List& list) { list.template move_to_back_if<int>([](int const&) noexcept { return true; }); };
static_assert(!TakesNamedBrand<FixedList<int, 2>>);

// map_list gives a list of the same capacity and count, with no Option, and
// try_map_list gives a Result whose error is the first error of the function.
enum class MapRefusal : std::uint8_t {
    odd,
};
[[nodiscard]] consteval int maps_each_element() noexcept {
    FixedList<int, 4> numbers;
    for (int value = 1; value <= 3; ++value) {
        static_cast<void>(numbers.append(value).expect("the list has room"));
    }
    FixedList<Owner, 4> const owners =
        map_list(FixedList<int, 4>{numbers}, [](int value) noexcept { return Owner{value * 10}; });
    int total = static_cast<int>(owners.size());
    for (Owner const& owner : owners) {
        total += owner.value;
    }
    auto const halves = try_map_list(FixedList<int, 4>{numbers}, [](int value) noexcept -> Result<int, MapRefusal> {
        if (value % 2 != 0) return err(MapRefusal::odd);
        return value / 2;
    });
    bool const is_refused = halves.err().is_some();
    FixedList<int, 4> evens;
    static_cast<void>(evens.append(2).expect("the list has room"));
    static_cast<void>(evens.append(4).expect("the list has room"));
    auto halved = try_map_list(std::move(evens), [](int value) noexcept -> Result<int, MapRefusal> {
        if (value % 2 != 0) return err(MapRefusal::odd);
        return value / 2;
    });
    total += std::move(halved).match(
        [](FixedList<int, 4> list) noexcept {
            int sum = 0;
            for (int const half : list) {
                sum += half * 1000;
            }
            return sum;
        },
        [](MapRefusal) noexcept { return -1000000; });
    return is_refused ? total : -1;
}
static_assert(maps_each_element() == 3 + 10 + 20 + 30 + 1000 + 2000);
static_assert(std::is_same_v<decltype(map_list(std::declval<FixedList<int, 4>>(),
                                               [](int value) noexcept { return static_cast<long>(value); })),
                             FixedList<long, 4>>);

// map_list_copies gives the list that map_list gives, and the named list stays with
// its elements, in a constant evaluation too.  A function that reads the list in its
// capture passes the gate, and one that can write it does not.
[[nodiscard]] consteval bool maps_a_copy_of_each_element() noexcept {
    FixedList<int, 4> numbers;
    FixedList<Owner, 4> const none_yet = map_list_copies(numbers, [](int value) noexcept { return Owner{value}; });
    int count = 0;
    while (count < 3) {
        ++count;
        static_cast<void>(numbers.append(count).expect("the list has room"));
    }
    FixedList<Owner, 4> const owners =
        map_list_copies(numbers, [count](int value) noexcept { return Owner{value * 10 + count}; });
    int total = 0;
    for (Owner const& owner : owners) {
        total = total * 100 + owner.value;
    }
    return none_yet.size() == 0 && total == 132333 && numbers.size() == 3;
}
static_assert(maps_a_copy_of_each_element());
template <class Held>
struct AddsOneBeside final {
    Held held{};
    [[nodiscard]] int operator()(int value) const noexcept { return value + 1; }
};
static_assert(ListCopyMapFunction<AddsOneBeside<FixedList<int, 4> const&>, int, 4>
              && ListCopyMapFunction<AddsOneBeside<FixedList<int, 3>&>, int, 4>
              && !ListCopyMapFunction<AddsOneBeside<FixedList<int, 4>&>, int, 4>
              && !ListCopyMapFunction<AddsOneBeside<void*>, int, 4>);

// widen_list gives the elements of a list, in order, in a list of a capacity
// at least its own, with no Option, in a constant evaluation too.  The first
// digit is the count.  The fixtures neg_core_fixed_list_widen_to_smaller and
// neg_core_fixed_list_widen_of_named_list show the refusals of a smaller
// capacity and of a named list.
[[nodiscard]] consteval int widens_each_element() noexcept {
    FixedList<int, 2> pair{};
    static_cast<void>(pair.append(4).expect("the list has room"));
    static_cast<void>(pair.append(7).expect("the list has room"));
    FixedList<int, 5> const wide = widen_list<5>(std::move(pair));
    int digits = static_cast<int>(wide.size());
    for (int const value : wide) {
        digits = digits * 10 + value;
    }
    return digits;
}
static_assert(widens_each_element() == 247);
static_assert(std::is_same_v<decltype(widen_list<8>(std::declval<FixedList<int, 4>>())), FixedList<int, 8>>);

// fill_list gives the value of each position whose Option holds one, in the
// order of the positions, with no Option, in a constant evaluation too.  The
// first digit is the count.  The fixture neg_core_fixed_list_fill_without_option
// shows the refusal of a function that gives no Option.
[[nodiscard]] consteval int fills_each_position() noexcept {
    FixedList<int, 5> const even = fill_list<5>([](Index<5> position) noexcept {
        return position.raw() % 2 == 0 ? Option<int>::some(static_cast<int>(position.raw()) + 1) : Option<int>{none};
    });
    int digits = static_cast<int>(even.size());
    for (int const value : even) {
        digits = digits * 10 + value;
    }
    return digits;
}
static_assert(fills_each_position() == 3135);
static_assert(
    std::is_same_v<decltype(fill_list<3>([](Index<3>) noexcept { return Option<long>{none}; })), FixedList<long, 3>>);

}  // namespace detail::list_checks

}  // namespace foundation::core
