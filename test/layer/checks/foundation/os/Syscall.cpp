// The compile-time checks of foundation/os/Syscall.h.

#include <foundation/os/Syscall.h>

#include <foundation/core/Text.h>
#include <foundation/reflect/EnumName.h>

#include <cstddef>
#include <meta>

namespace foundation::os {

namespace detail::syscall_checks {

// The names of the deny rows of the rule syscalls in utils/rule-table.txt, in
// the order of the rows, with one space between two names.  The C library
// owns the state that each such call changes, so the base does not issue one
// raw.  The test assay_guard_test_denied_syscalls fails when this text and the
// deny rows of the table hold different names.
inline constexpr core::TextView kDeniedCalls =
    "rt_sigaction rt_sigprocmask rt_sigreturn rt_sigsuspend rt_sigpending rt_sigtimedwait rt_sigqueueinfo "
    "rt_tgsigqueueinfo sigaltstack signalfd signalfd4 kill tkill tgkill pidfd_send_signal "
    "clone clone3 fork vfork "
    "set_robust_list set_tid_address arch_prctl set_thread_area rseq "
    "setuid setgid setreuid setregid setresuid setresgid setgroups setfsuid setfsgid "
    "brk "
    "exit exit_group";

// True when an enumerator of E has the name of the call.  Linear in the
// enumerators of E.
template <reflect::ScopedEnum E>
[[nodiscard]] consteval bool names_call(core::TextView call) {
    for (std::meta::info enumerator : std::meta::enumerators_of(^^E)) {
        if (core::identifier_text(enumerator) == call) return true;
    }
    return false;
}

// True when an enumerator of E has the name of a call of the list.  Linear in
// the characters of the list times the enumerators of E.
template <reflect::ScopedEnum E>
[[nodiscard]] consteval bool names_a_denied_call() {
    std::size_t start = 0;
    std::size_t index = 0;
    for (char const character : kDeniedCalls) {
        if (character == ' ') {
            if (names_call<E>(kDeniedCalls.window(start, index - start).value_or(core::TextView{}))) return true;
            start = index + 1;
        }
        ++index;
    }
    return names_call<E>(kDeniedCalls.window(start, index - start).value_or(core::TextView{}));
}

// An enumeration with one denied name in the middle of the list and one at
// its end, and an enumeration with no denied name.
enum class DeniedProbe : unsigned char {
    read,
    kill
};
enum class LastDeniedProbe : unsigned char {
    read,
    exit_group
};
enum class AdmittedProbe : unsigned char {
    read,
    futex
};

}  // namespace detail::syscall_checks

// No enumerator of Syscall names a call of a deny row of the rule syscalls,
// so no door of raw_syscall issues one.  The rule syscalls refuses a call of
// syscall() with the number of one.
static_assert(!detail::syscall_checks::names_a_denied_call<Syscall>(),
              "foundation/os/Syscall.h: an enumerator of Syscall names a call of a deny row of the rule syscalls in "
              "utils/rule-table.txt.  The C library owns the state of that call: call the function of the C library "
              "through its door, and remove the enumerator");

// The check reads each name of the list: it finds kill and the last name
// exit_group, and no name in an enumeration of two calls that no row denies.
static_assert(detail::syscall_checks::names_a_denied_call<detail::syscall_checks::DeniedProbe>());
static_assert(detail::syscall_checks::names_a_denied_call<detail::syscall_checks::LastDeniedProbe>());
static_assert(!detail::syscall_checks::names_a_denied_call<detail::syscall_checks::AdmittedProbe>());

}  // namespace foundation::os
