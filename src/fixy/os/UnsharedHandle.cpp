// The table of the unshared handles of the process (fixy/os/UnsharedHandle.h), and the fork
// hook that closes their numbers in a child.

#include <fixy/os/UnsharedHandle.h>

#include <fixy/os/Fd.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>

#include <cstdint>

namespace fixy::os::detail {

namespace core = ::foundation::core;
using ::foundation::os::Errno;
using ::foundation::os::OpenNumber;
using ::foundation::os::OwnerProcess;

// A cell holds the number of a handle plus one, and zero is a free cell.  A child reads the
// table in its fork, where it has one thread.
struct UnsharedNumbers {
    core::Atomic<int> cells[kUnsharedHandles]{};
    // One after the start step added the fork hook of the process.
    core::Atomic<std::uint32_t> is_hooked{std::uint32_t{0}};
};

CRUCIBLE_PROCESS_WIDE inline constinit UnsharedNumbers unshared_numbers{};

namespace {

// The word of the table for number.  A number is below descriptor_generation_slots of
// fixy/os/Fd.h, so the sum fits.
[[nodiscard]] constexpr int cell_word_of(OpenNumber number) noexcept { return number.raw() + 1; }

// The number 0, which a process with no standard input gives, is no free cell.
static_assert(cell_word_of(OpenNumber::admit(0).expect("0 is a number")) != 0);

// Closes each number of the parent in a child, and empties the table there.
void close_unshared_numbers_in_child() noexcept {
    for (core::Atomic<int>& cell : unshared_numbers.cells) {
        int const held = cell.exchange_acq_rel(0);
        if (held != 0) ::fixy::fs::detail::close_owned_descriptor_(held - 1);
    }
}

}  // namespace

// Each library that holds the base runs the step, and the table of the fork hooks is one for
// the process.  So a step after the first one adds nothing.
void close_unshared_numbers_in_each_child_() noexcept {
    if (unshared_numbers.is_hooked.exchange_acq_rel(1) != 0) return;
    ::foundation::os::register_fork_hooks(
        ::foundation::os::ForkHooks{.prepare = nullptr, .parent = nullptr, .child = &close_unshared_numbers_in_child})
        .expect("the C library registers the fork handlers");
}

core::Result<OwnerProcess, Errno> hold_unshared_number_(int descriptor) noexcept {
    CRUCIBLE_TRY(process, OwnerProcess::try_begin());
    CRUCIBLE_TRY(number, OpenNumber::admit(descriptor));
    for (core::Atomic<int>& cell : unshared_numbers.cells) {
        if (cell.load_acquire() == 0 && cell.cas_acq_rel(0, cell_word_of(number)).is_ok()) return process;
    }
    return core::err(Errno::emfile);
}

void free_unshared_number_(int descriptor) noexcept {
    for (OpenNumber const number : OpenNumber::admit(descriptor).ok()) {
        for (core::Atomic<int>& cell : unshared_numbers.cells) {
            if (cell.load_acquire() == cell_word_of(number) && cell.cas_acq_rel(cell_word_of(number), 0).is_ok())
                return;
        }
    }
}

}  // namespace fixy::os::detail
