// The compile-time checks of foundation/Platform.h.

#include <foundation/Platform.h>

#include <foundation/core/Choice.h>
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
// form of declaration that the tree marks: an inline variable, a thread-local
// cell of CRUCIBLE_THREAD_CELL, an inline function that holds the object as a
// static local, and a static member function and a static data member of a
// class.
CRUCIBLE_PROCESS_WIDE inline constinit int marked_variable = 0;
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local int marked_per_thread = 0;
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

// An object that CRUCIBLE_PROCESS_WIDE marks holds no owning sum by value,
// because each thread of the process can reach it, and a borrow match of an
// owning sum counts its lend with plain steps (the process-wide objects of
// foundation/core/Choice.h).  A walk unit compiles this check after each
// header, so the check reads each marked object of foundation, fixy and
// crucible that a header declares.  It enters the object of an Immortal, such
// as the chunk source of the root of the allocator.  The fixtures
// neg_process_wide_owning_sum, neg_process_wide_holder_of_owning_sum and
// neg_process_wide_immortal_of_owning_sum show the refusals.  The check has
// three gaps:
//   - A static local of a function that no marker names.  The check reads a
//     static local only through the marked inline function that gives a
//     reference to it.  The rule process-wide-state of the quarantine plugin
//     holds each object of static storage to the marker or to its ledger.
//   - An object of static storage in a source file of src/ or vessel/.  No
//     header declares it, so no walk unit reads it.
//   - A template.  The marker has no effect on a template, and the check
//     reads no instance that no header names.  The concepts of the template
//     bound its arguments.
[[nodiscard]] consteval std::meta::info first_marked_owning_sum() {
    std::meta::info found{};
    auto const visit = [&found](std::meta::info member) {
        if (!std::meta::is_namespace(member) || std::meta::is_namespace_alias(member)) return false;
        if (!reflect::has_identifier_named(member, "foundation") && !reflect::has_identifier_named(member, "fixy")
            && !reflect::has_identifier_named(member, "crucible")) {
            return false;
        }
        found = core::detail::first_process_wide_owning_sum_(member);
        return found != std::meta::info{};
    };
    static_cast<void>(reflect::find_member(^^::, std::meta::access_context::unprivileged(), visit));
    return found;
}
static_assert(first_marked_owning_sum() == std::meta::info{},
              "an object that CRUCIBLE_PROCESS_WIDE marks holds an owning sum by value.  Hold the sum in a ProofCell "
              "of fixy/handle/ProofCell.h, or behind a door that takes the proof of one thread.  The next message "
              "names the object");
static_assert(first_marked_owning_sum() == std::meta::info{}, std::meta::display_string_of(first_marked_owning_sum()));

}  // namespace detail::platform_checks

}  // namespace foundation
