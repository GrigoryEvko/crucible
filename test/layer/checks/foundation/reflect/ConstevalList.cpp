// The compile-time checks of foundation/reflect/ConstevalList.h.

#include <foundation/reflect/ConstevalList.h>

#include <type_traits>

namespace foundation::reflect {

namespace detail::consteval_list_self_test {

enum class Kind : unsigned char {
    first = 1,
    second = 2,
    third = 4
};
enum class Empty : unsigned char {
};

struct Mark {
    int const value;
};
struct OtherMark {};
struct Base {};
struct Holder : Base {
    int number = 0;
    static inline int shared = 0;
};
[[= Mark{3}]][[= OtherMark{}]] void marked_function();
template <class...>
struct Tags;
int function_of_two(int, char);

inline constexpr std::meta::access_context kContext = std::meta::access_context::current();

consteval bool is_at(ConstevalList<std::meta::info> const& list, std::size_t index, std::meta::info item) {
    return list[index] == item;
}

// Each query gives the result of <meta> in its order.
static_assert(read_enumerators(^^Kind).size() == 3 && read_enumerators(^^Empty).is_empty());
static_assert(is_at(read_enumerators(^^Kind), 0, ^^Kind::first));
static_assert(is_at(read_enumerators(^^Kind), 2, ^^Kind::third));
static_assert(is_at(read_template_arguments(^^Tags<int, char>), 1, ^^char));
static_assert(read_template_arguments(^^Tags<>).is_empty());
static_assert(read_parameters(^^function_of_two).size() == 2);
static_assert(std::meta::type_of(read_bases(^^Holder, kContext)[0]) == ^^Base);
static_assert(read_nonstatic_data_members(^^Holder, kContext)[0] == ^^Holder::number);
static_assert(read_static_data_members(^^Holder, kContext)[0] == ^^Holder::shared);
static_assert(read_members(^^Holder, kContext).contains(^^Holder::number));
static_assert(read_annotations(^^marked_function).size() == 2);
static_assert(read_annotations(^^marked_function, ^^Mark).size() == 1);
static_assert(std::meta::extract<Mark>(read_annotations(^^marked_function, ^^Mark)[0]).value == 3);

// A mark of a family: its type derives from the class of the family at any depth, or
// it is that class.  An annotation that is no class value is of no family, and an
// exact read of the family sees no derived mark.
struct MarkFamily {};
struct NearMark : MarkFamily {};
struct FarMark final : NearMark {};
struct Plain {};
struct[[= OtherMark{}]] MarkedByOther {};
struct[[= OtherMark{}]][[= FarMark{}]] MarkedByFamily {};
struct[[= MarkFamily{}]] MarkedByRoot {};
struct[[= 1]] MarkedByNumber {};
static_assert(carries_annotation_from(^^MarkedByFamily, ^^MarkFamily)
              && carries_annotation_from(^^MarkedByFamily, ^^NearMark));
static_assert(carries_annotation_from(^^MarkedByRoot, ^^MarkFamily)
              && !carries_annotation_from(^^MarkedByRoot, ^^NearMark));
static_assert(!carries_annotation_from(^^Plain, ^^MarkFamily)
              && !carries_annotation_from(^^MarkedByOther, ^^MarkFamily));
static_assert(!carries_annotation_from(^^MarkedByNumber, ^^MarkFamily));
static_assert(read_annotations(^^MarkedByFamily, ^^MarkFamily).is_empty());

// The answers with no list agree with the list.
static_assert(count_template_arguments(^^Tags<int, char>) == 2 && count_template_arguments(^^Tags<>) == 0);
static_assert(template_argument_at(^^Tags<int, char>, 0) == ^^int);

// A list grows past its first storage, and it keeps each item in its order.
consteval bool grows_in_order() {
    ConstevalList<int> list;
    for (int item = 0; item < 40; ++item)
        list.push(item);
    int next = 0;
    for (int item : list) {
        if (item != next) return false;
        ++next;
    }
    return list.size() == 40 && next == 40 && list[39] == 39;
}
static_assert(grows_in_order());

// A walk of an empty list runs no step, with and without an earlier item.
consteval int count_of_walk_of_none() {
    int steps = 0;
    ConstevalList<int> list;
    for (int item : list)
        steps += item + 1;
    list.push(5);
    static_cast<void>(list.pop());
    for (int item : list)
        steps += item + 1;
    return steps;
}
static_assert(count_of_walk_of_none() == 0);

// pop gives the items from the last one back, and a push after it takes the
// place of the item that left.
consteval bool pops_the_last_item() {
    ConstevalList<int> list;
    list.push(1);
    list.push(2);
    if (list.pop() != 2) return false;
    list.push(3);
    return list.size() == 2 && list.pop() == 3 && list.pop() == 1 && list.is_empty();
}
static_assert(pops_the_last_item());

// append puts the items after the ones that the list holds, also past the
// storage of the list, and it leaves the other list as it was.
consteval bool appends_after_its_items() {
    ConstevalList<std::meta::info> list = read_template_arguments(^^Tags<int, char>);
    ConstevalList<std::meta::info> const more = read_enumerators(^^Kind);
    list.append(more);
    list.append(more);
    bool const holds_both = is_at(list, 0, ^^int) && is_at(list, 2, ^^Kind::first) && is_at(list, 7, ^^Kind::third);
    return holds_both && list.size() == 8 && more.size() == 3;
}
static_assert(appends_after_its_items());

// A move gives each item to the new list, which takes more items after them.
// The storage has one owner, so the evaluation ends with no second delete.
consteval bool moves_its_items() {
    ConstevalList<int> from;
    from.push(7);
    ConstevalList<int> to{static_cast<ConstevalList<int>&&>(from)};
    to.push(8);
    return to.size() == 2 && to[0] == 7 && to[1] == 8;
}
static_assert(moves_its_items());

// <meta> takes a list as a range of reflections.
consteval std::meta::info tags_with_front(std::meta::info front, std::meta::info tags) {
    ConstevalList<std::meta::info> arguments;
    arguments.push(front);
    arguments.append(read_template_arguments(tags));
    return std::meta::substitute(^^Tags, arguments);
}
static_assert(std::is_same_v<typename[:tags_with_front(^^long, ^^Tags<int, char>):], Tags<long, int, char>>);

// A read below the count is a constant expression.  A read at the count is
// not one, also where the storage of the list goes on.
consteval int item_of_three(std::size_t index) {
    ConstevalList<int> list;
    list.push(10);
    list.push(11);
    list.push(12);
    return list[index];
}
consteval int pops_of_one(int count) {
    ConstevalList<int> list;
    list.push(1);
    int sum = 0;
    for (int step = 0; step < count; ++step)
        sum += list.pop();
    return sum;
}
template <std::size_t Index>
concept readable_at = requires { typename std::integral_constant<int, item_of_three(Index)>; };
template <int Count>
concept poppable = requires { typename std::integral_constant<int, pops_of_one(Count)>; };
template <std::size_t Index>
concept has_template_argument =
    requires { typename std::integral_constant<std::meta::info, template_argument_at(^^Tags<int, char>, Index)>; };
static_assert(readable_at<2>);
static_assert(!readable_at<3>, "a read at the count of a list is no constant expression");
static_assert(poppable<1>);
static_assert(!poppable<2>, "a pop of an empty list is no constant expression");
static_assert(has_template_argument<1>);
static_assert(!has_template_argument<2>, "a template argument at the count is no constant expression");

// A list does not copy, and it does not take the items of another list.
static_assert(!std::is_copy_constructible_v<ConstevalList<int>> && !std::is_copy_assignable_v<ConstevalList<int>>);
static_assert(!std::is_move_assignable_v<ConstevalList<int>>);

}  // namespace detail::consteval_list_self_test

}  // namespace foundation::reflect
