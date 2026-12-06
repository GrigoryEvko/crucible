// The compile-time checks of foundation/Platform.h.

#include <foundation/Platform.h>

#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>

namespace foundation {

namespace detail::platform_checks {

// The count of the annotations of the class MARK on the entity.
[[nodiscard]] consteval unsigned long marks_of(std::meta::info entity, std::meta::info mark) {
    return reflect::typed_annotations_of(entity, mark).count;
}

// The parameter of the function with the name.
template <class Name>
[[nodiscard]] consteval std::meta::info parameter_named(std::meta::info function, Name const& name) {
    return reflect::find_parameter(
        function, [&name](std::meta::info parameter) { return reflect::has_identifier_named(parameter, name); });
}

// CRUCIBLE_PROCESS_WIDE gives its annotation beside its attributes on each
// form of declaration that the tree marks: an inline variable, a thread_local
// variable with a model of its storage, an inline function that holds the
// object as a static local, and a static member function and a static data
// member of a class.
CRUCIBLE_PROCESS_WIDE inline constinit int marked_variable = 0;
CRUCIBLE_PROCESS_WIDE [[gnu::tls_model("initial-exec")]] inline constinit thread_local int marked_per_thread = 0;
CRUCIBLE_PROCESS_WIDE [[nodiscard]] inline int& marked_holder() noexcept {
    static constinit int held = 0;
    return held;
}
struct Holder {
    [[nodiscard]] CRUCIBLE_PROCESS_WIDE static int& marked_member_holder() noexcept {
        static constinit int held = 0;
        return held;
    }
    CRUCIBLE_PROCESS_WIDE static inline constinit int marked_member = 0;
    static inline constinit int unmarked_member = 0;
};
inline constinit int unmarked_variable = 0;

static_assert(marks_of(^^marked_variable, ^^process_wide) == 1);
static_assert(marks_of(^^marked_per_thread, ^^process_wide) == 1);
static_assert(marks_of(^^marked_holder, ^^process_wide) == 1);
static_assert(marks_of(^^Holder::marked_member_holder, ^^process_wide) == 1);
static_assert(marks_of(^^Holder::marked_member, ^^process_wide) == 1);
static_assert(marks_of(^^Holder::unmarked_member, ^^process_wide) == 0);
static_assert(marks_of(^^unmarked_variable, ^^process_wide) == 0);

// CRUCIBLE_LIFETIMEBOUND gives its annotation to a parameter, also to an
// explicit object parameter.  A parameter collects the annotation of each of
// its declarations, so a declaration and a definition that spell the mark
// give two.  Each check reads its function before the deleted twin, so the
// name names one function and no overload set.
[[nodiscard]] constexpr int const& first_of(int const& value CRUCIBLE_LIFETIMEBOUND, int const& other) noexcept {
    static_cast<void>(other);
    return value;
}
static_assert(marks_of(parameter_named(^^first_of, "value"), ^^lifetime_bound) == 1);
static_assert(marks_of(parameter_named(^^first_of, "other"), ^^lifetime_bound) == 0);
int const& first_of(int const&& value, int const& other) =
    delete("the result borrows the first argument, so the argument must not be a temporary");

[[nodiscard]] constexpr int const& declared_first(int const& value CRUCIBLE_LIFETIMEBOUND) noexcept;
[[nodiscard]] constexpr int const& declared_first(int const& value CRUCIBLE_LIFETIMEBOUND) noexcept { return value; }
static_assert(marks_of(parameter_named(^^declared_first, "value"), ^^lifetime_bound) == 2);
int const&
declared_first(int const&& value) = delete("the result borrows the argument, so the argument must not be a temporary");

struct Owner {
    int value = 0;
    [[nodiscard]] constexpr int const& read(this Owner const& self CRUCIBLE_LIFETIMEBOUND) noexcept {
        return self.value;
    }
    static_assert(marks_of(parameter_named(^^read, "self"), ^^lifetime_bound) == 1);
    void read(this Owner const&& self) = delete("the result borrows the owner, so the owner must not be a temporary");
};

}  // namespace detail::platform_checks

}  // namespace foundation
