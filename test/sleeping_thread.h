#pragma once

// A thread that sleeps in the kernel, for a test that drives the order of a sleep and the act that ends it.
//
//   sleeps_with_no_deadline(thread)   true when the kernel holds the thread in a futex wait with no deadline
//   has_sleeper(is_asked)             the same for one of the threads of the process for which is_asked(id) is true
//   kIsUnderEmulator                  true under qemu user mode, which gives the call of the emulator and not the one of
//                                     the thread, so a test asks neither function there
//
// The build of the test reads the emulator (crucible_test_reads_emulator of test/CMakeLists.txt).

#include <fixy/Ctx.h>
#include <fixy/os/Process.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Text.h>
#include <foundation/core/TextJoin.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/File.h>
#include <foundation/os/PathText.h>

#include <cstdint>

namespace crucible::test {

inline constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

// True when a text of the file syscall of a thread names a futex wait with no deadline.  The file
// of a sleeping thread gives the number of its call and then the arguments, and the fourth
// argument of a futex wait is the address of the deadline.  The file of a thread that runs holds
// "running".
[[nodiscard]] inline bool names_a_wait_with_no_deadline(::foundation::core::TextView call) noexcept {
    std::uint32_t word = 0;
    ::foundation::core::FixedText<32> deadline{};
    for (char const character : call) {
        if (character == ' ')
            ++word;
        else if (word == 4)
            static_cast<void>(deadline.append(character));
    }
    return deadline.view() == ::foundation::core::TextView{"0x0"};
}

// Complexity: O(n) in the threads of the process.
template <class IsAsked>
[[nodiscard]] bool has_sleeper(IsAsked const& is_asked) noexcept {
    constexpr ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    bool is_found = false;
    auto read_call = [&is_found, &is_asked, &test](::foundation::os::DirectoryEntry const& entry) noexcept {
        std::uint32_t const thread = ::foundation::core::parse<std::uint32_t>(entry.name().view()).value_or(0);
        if (thread == 0 || !is_asked(::fixy::process::ThreadId{thread})) return ::foundation::os::Visit::proceed;
        auto const path =
            ::foundation::os::join_absolute_path<320>(::foundation::core::TextLiteral{"proc/self/task/"}, entry.name(),
                                                      ::foundation::core::TextLiteral{"/syscall"});
        ::foundation::core::FixedText<256> call{};
        static_cast<void>(::foundation::os::read_file(test.cap().io, test.cap().block, path.c_text(), call));
        is_found = names_a_wait_with_no_deadline(call.view());
        return is_found ? ::foundation::os::Visit::stop : ::foundation::os::Visit::proceed;
    };
    static_cast<void>(::foundation::os::for_each_entry(test.cap().io, test.cap().block, test.cap().nondet,
                                                       "/proc/self/task", read_call));
    return is_found;
}

[[nodiscard]] inline bool sleeps_with_no_deadline(::fixy::process::ThreadId thread) noexcept {
    return has_sleeper([thread](::fixy::process::ThreadId other) noexcept { return other == thread; });
}

}  // namespace crucible::test
