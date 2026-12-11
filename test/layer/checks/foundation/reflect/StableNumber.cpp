// The compile-time checks of foundation/reflect/StableNumber.h.

#include <foundation/reflect/StableNumber.h>

namespace foundation::reflect {

namespace detail::stable_number_checks {

struct Plain {};
struct[[= stable_number{7}]] Seven {};
struct[[= stable_number{3}]][[= stable_number{4}]] Twice {};
struct[[= stable_number{stable_number_bound}]] AtTheBound {};
enum class[[= stable_number{9}]] NumberedKind : unsigned char {
    only
};
struct Incomplete;

// An entity with no number, with one, with two, and with one at the bound.
static_assert(declared_stable_number_of(^^Plain).count == 0);
static_assert(declared_stable_number_of(^^Seven).count == 1 && declared_stable_number_of(^^Seven).value == 7);
static_assert(is_valid_stable_number(declared_stable_number_of(^^Seven)));
static_assert(declared_stable_number_of(^^Twice).count == 2);
static_assert(!is_valid_stable_number(declared_stable_number_of(^^Twice)));
static_assert(!is_valid_stable_number(declared_stable_number_of(^^AtTheBound)));
static_assert(!is_valid_stable_number(declared_stable_number_of(^^Plain)));

// An enumeration can declare a number, and an incomplete class or a
// fundamental type declares none.
static_assert(declared_stable_number_of(^^NumberedKind).value == 9);
static_assert(declared_stable_number_of(^^Incomplete).count == 0);
static_assert(declared_stable_number_of(^^int).count == 0);

// Two classes of two names that declare one number give one number, so a
// rename of the class keeps its number.
namespace moved {
struct[[= stable_number{7}]] SevenElsewhere {};
}  // namespace moved
static_assert(declared_stable_number_of(^^moved::SevenElsewhere).value == declared_stable_number_of(^^Seven).value);

}  // namespace detail::stable_number_checks

}  // namespace foundation::reflect
