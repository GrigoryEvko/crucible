// The door of fixy/os/Args.h: the start-up hook that keeps the arguments of
// the process, and args().
//
// The hook relies on the C library of the platform, glibc.  glibc calls each
// function of the init array with three arguments: argc, argv and envp.  It
// does so for the init array of the program (the start of the process, in
// __libc_start_main) and for the init array of each shared library, also of
// a library that dlopen loads after the start (_dl_init gives each such
// library the argc and the argv of the process).  So each copy of the door
// gets the same two words, and no caller of the door gives them.
//
// The two words live in one cell of the process (CRUCIBLE_PROCESS_WIDE), so
// the program and each shared library read one record.  The first hook of
// the process writes the record, and each later hook finds it written and
// writes nothing.  The first hook runs before main, or in the dlopen of the
// first library that holds the door, before any code of that library runs.
// Each read comes after that write: a thread that reads starts after main
// starts, or it reaches the door through the dlopen that ran the write.  So
// the read needs no atomic.  A read before the write ends the process.

#include <fixy/os/Args.h>

#include <foundation/Platform.h>
#include <foundation/StartOrder.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>

#include <cstddef>

namespace fixy::os {

namespace detail {

// The arguments of the process, the count of the arguments before the run of
// reserved arguments at the end (the reserved arguments of fixy/os/Args.h),
// and the mark of the write of the hook.
struct ProcessArguments {
    char const* const* first = nullptr;
    std::size_t count = 0;
    std::size_t visible = 0;
    bool is_written = false;
};

CRUCIBLE_PROCESS_WIDE inline constinit ProcessArguments g_process_arguments{};

namespace {

// The count of the arguments that the C library gave.  A count below zero,
// a null argv, or a null text below the count is no array of the runtime,
// and it ends the process.  The check runs one time, in the first hook.
// Complexity: O(n) in the count.
[[nodiscard]] std::size_t checked_count(int argc, char const* const* argv) noexcept {
    if (argv == nullptr) [[unlikely]] {
        ::foundation::core::fatal("fixy::os::args: the C library gave a null argv");
    }
    std::size_t const count = ::foundation::core::narrow<std::size_t>(argc).expect(
        "fixy::os::args: the C library gave a negative count of the arguments");
    for (std::size_t position = 0; position < count; ++position) {
        if (argv[position] == nullptr) [[unlikely]] {
            ::foundation::core::fatal("fixy::os::args: the C library gave a null text below the count");
        }
    }
    return count;
}

// The start of each reserved argument.
constexpr ::foundation::core::TextView kReservedPrefix{"--crucible-"};

// The count of the arguments before the run of reserved arguments at the end
// of the count arguments at first.  Complexity: linear in the characters of
// that run.
[[nodiscard]] std::size_t visible_count(char const* const* first, std::size_t count) noexcept {
    std::size_t visible = count;
    while (visible > 0
           && ::foundation::core::starts_with(c_text_of_argument_(first[visible - 1]).view(), kReservedPrefix)) {
        --visible;
    }
    return visible;
}

// The hook of the record, at the start step process_arguments of
// foundation/StartOrder.h: after the start-up check of the kernel floor, and
// before each constructor with no priority, so a static object of a program
// reads the arguments.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::process_arguments))]] void
keep_process_arguments(int argc, char** argv, char** /*environment*/) noexcept {
    if (g_process_arguments.is_written) return;
    char const* const* const first = argv;
    std::size_t const count = checked_count(argc, first);
    g_process_arguments =
        ProcessArguments{.first = first, .count = count, .visible = visible_count(first, count), .is_written = true};
}

// The name of a reserved argument, after kReservedPrefix and before its =.
[[nodiscard]] constexpr ::foundation::core::TextView name_of(ReservedArgument which) noexcept {
    switch (which) {
        case ReservedArgument::heap_pad:
            return ::foundation::core::TextView{"heap-pad"};
        case ReservedArgument::temporary_directory:
            return ::foundation::core::TextView{"temporary-directory"};
        case ReservedArgument::host_profile_directory:
            return ::foundation::core::TextView{"host-profile-directory"};
        default:
            ::foundation::core::unreachable();
    }
}

}  // namespace

}  // namespace detail

Args args() noexcept {
    CRUCIBLE_FATAL_INVARIANT(detail::g_process_arguments.is_written);
    return Args{detail::g_process_arguments.first, detail::g_process_arguments.visible};
}

::foundation::core::Option<::foundation::core::TextView> reserved_argument(ReservedArgument which) noexcept {
    CRUCIBLE_FATAL_INVARIANT(detail::g_process_arguments.is_written);
    ::foundation::core::TextView const name = detail::name_of(which);
    std::size_t const head = detail::kReservedPrefix.size() + name.size();
    for (std::size_t position = detail::g_process_arguments.visible; position < detail::g_process_arguments.count;
         ++position) {
        ::foundation::core::TextView const argument =
            detail::c_text_of_argument_(detail::g_process_arguments.first[position]).view();
        ::foundation::core::TextView const rest = argument.suffix_after(detail::kReservedPrefix.size());
        bool const is_named = argument.size() > head && ::foundation::core::starts_with(rest, name)
                           && rest.suffix_after(name.size()).prefix_up_to(1) == ::foundation::core::TextView{"="};
        if (is_named)
            return ::foundation::core::Option<::foundation::core::TextView>::some(argument.suffix_after(head + 1));
    }
    return ::foundation::core::none;
}

::foundation::core::Option<::foundation::core::ByteCount> reserved_heap_pad() noexcept {
    using Pad = ::foundation::core::Option<::foundation::core::ByteCount>;
    return reserved_argument(ReservedArgument::heap_pad)
        .match([](::foundation::core::TextView value) noexcept { return check_test_heap_pad(value); },
               [] noexcept -> Pad { return ::foundation::core::none; });
}

::foundation::core::Option<DirectoryPath> reserved_directory(ReservedArgument which) noexcept {
    using Directory = ::foundation::core::Option<DirectoryPath>;
    return reserved_argument(which).match(
        [](::foundation::core::TextView value) noexcept { return check_directory_path(value); },
        [] noexcept -> Directory { return ::foundation::core::none; });
}

}  // namespace fixy::os
