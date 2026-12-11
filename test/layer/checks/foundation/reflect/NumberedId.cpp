// The compile-time checks of foundation/reflect/NumberedId.h.

#include <foundation/reflect/NumberedId.h>

namespace foundation::reflect {

namespace detail::numbered_id_checks {

inline constexpr numbered_family family{.name = "the checks of NumberedId.h"};

struct[[= stable_number{7}]] Grow {};
struct[[= stable_number{8}]] Shrink {};
enum class[[= stable_number{9}]] Phase : unsigned char {
    early = 1,
    late = 2,
};
template <class T, int Count>
struct[[= stable_number{10}]] Batch {};
struct[[= stable_number{13}]] Pair {
    int first = 0;
    int second = 0;
};
template <Pair Value>
struct[[= stable_number{11}]] Keyed {};
template <Phase Value>
struct[[= stable_number{12}]] Phased {};

// A rename and a move to another namespace keep the id, because the id reads
// the number and not the name.
namespace moved {
struct[[= stable_number{7}]] Grown {};
template <class T, int Count>
struct[[= stable_number{10}]] Pile {};
}  // namespace moved
static_assert(numbered_id(^^Grow, family) == numbered_id(^^moved::Grown, family));
static_assert(numbered_id(^^Batch<Grow, 3>, family) == numbered_id(^^moved::Pile<moved::Grown, 3>, family));

// Each part of the tree moves the id: the number, a type argument, a value
// argument, a qualifier, a pointer and an array.
static_assert(numbered_id(^^Grow, family) != numbered_id(^^Shrink, family));
static_assert(numbered_id(^^Batch<Grow, 3>, family) != numbered_id(^^Batch<Shrink, 3>, family));
static_assert(numbered_id(^^Batch<Grow, 3>, family) != numbered_id(^^Batch<Grow, 4>, family));
static_assert(numbered_id(^^Grow, family) != numbered_id(^^Grow const, family));
static_assert(numbered_id(^^Grow, family) != numbered_id(^^Grow*, family));
static_assert(numbered_id(^^Grow[2], family) != numbered_id(^^Grow[3], family));

// A fundamental type has a fixed code of its own, and an enumeration value
// argument and a class value argument fold their values.
static_assert(numbered_id(^^int, family) != numbered_id(^^unsigned int, family));
static_assert(numbered_id(^^Phased<Phase::early>, family) != numbered_id(^^Phased<Phase::late>, family));
static_assert(numbered_id(^^Keyed<Pair{1, 2}>, family) != numbered_id(^^Keyed<Pair{2, 1}>, family));
static_assert(numbered_id(^^Keyed<Pair{1, 2}>, family) == numbered_id(^^Keyed<Pair{1, 2}>, family));

// A roster gives the number of a template that declares none, as the roster
// of the session registry does for its shapes.
template <class T>
struct Listed {};
struct[[= stable_number{14}]] Plain {};
inline constexpr numbered_entry row_of_the_checks{.entity = ^^Listed, .number = 20};
inline constexpr numbered_family rostered{
    .name = "the rostered checks", .roster = &row_of_the_checks, .roster_size = 1};
static_assert(numbered_id(^^Listed<Grow>, rostered) != numbered_id(^^Listed<Shrink>, rostered));
static_assert(numbered_id(^^Plain, rostered) == numbered_id(^^Plain, family));

// A function reads its number and the numbered ids of its signature: a
// rename keeps the id, another number or another signature moves it.
[[= stable_number{40}]] inline int scale(int value) { return value; }
[[= stable_number{40}]] inline int scale(Grow) { return 0; }
[[= stable_number{41}]] inline int shift(int value) { return value; }
namespace moved {
[[= stable_number{40}]] inline int resize(int value) { return value; }
}  // namespace moved
static_assert(numbered_function_id(^^moved::resize, family)
              == numbered_function_id(std::meta::reflect_function(*static_cast<int (*)(int)>(&scale)), family));
static_assert(numbered_function_id(^^shift, family) != numbered_function_id(^^moved::resize, family));
static_assert(numbered_function_id(std::meta::reflect_function(*static_cast<int (*)(Grow)>(&scale)), family)
              != numbered_function_id(^^moved::resize, family));

}  // namespace detail::numbered_id_checks

}  // namespace foundation::reflect
