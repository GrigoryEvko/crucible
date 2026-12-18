// The file door of the base (foundation/os/File.h).  It issues the raw
// primitive, and foundation/os/OpenFlags.h gives the words of the open.

#include <foundation/os/File.h>

#include <foundation/NoObject.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace detail {

// The source of the keys of the calls of this file (SyscallKey of
// foundation/os/Syscall.h).  The file door runs below each context, so no
// mint takes its keys from one.  The class is defined only in this file, so
// only this file makes its keys.  No object of the class exists.
class FileDoorKey final : ::foundation::NoObject<FileDoorKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }
};

}  // namespace detail

namespace {

// The flags of the open.  The close on exec keeps the descriptor out of a
// program that a thread of the process starts before the close.
constexpr int kReadOnly = kOpenReadOnly | kOpenCloseOnExec;

// Reads the open file DESCRIPTOR into BUFFER and closes it.  The close of a
// file that a read opened has no error that the caller can act on, so the
// door does not report one.
[[nodiscard]] core::Result<std::size_t, Errno> read_and_close(int descriptor, core::View<char> buffer) noexcept {
    char* const first = first_of_(core::detail::BaseLayerRead{}, buffer);
    std::size_t const capacity = buffer.size();
    std::size_t total = 0;
    bool is_at_end = false;
    bool has_failed = false;
    Errno failure = Errno::eio;
    while (!is_at_end && !has_failed && total < capacity) {
        result_of(raw_syscall(detail::FileDoorKey::make_<Syscall::read>(), descriptor, first + total, capacity - total))
            .match(
                [&](std::uint64_t taken) {
                    is_at_end = taken == 0;
                    total += static_cast<std::size_t>(taken);
                },
                [&](Errno error) {
                    if (error != Errno::eintr) {
                        failure = error;
                        has_failed = true;
                    }
                });
    }
    static_cast<void>(raw_syscall(detail::FileDoorKey::make_<Syscall::close>(), descriptor));
    if (has_failed) {
        return core::err(failure);
    }
    return total;
}

}  // namespace

core::Result<std::size_t, Errno> detail::read_file_floor_(AbsoluteCText path, core::View<char> buffer) noexcept {
    char const* const first = core::detail::c_text_first_(path.c_text());
    // The path is absolute, so the open takes no resolve flag.  A kernel with
    // OPENAT2_REGULAR opens a regular file only, and each other kernel opens
    // the path with openat.
    core::Option<FlagAdmitted<KernelFlag::open_regular_only>> const regular =
        mint_flag_admitted<KernelFlag::open_regular_only>(running_kernel());
    return result_of_restarted([first, &regular] {
               return regular.match(
                   [first](FlagAdmitted<KernelFlag::open_regular_only> const& proof) noexcept {
                       OpenHow const how{.flags = regular_only_word(OpenHowFlags{kReadOnly}, proof).raw()};
                       return raw_syscall(detail::FileDoorKey::make_<Syscall::openat2>(), kAtCurrentDirectory, first,
                                          static_cast<void const*>(&how), sizeof how);
                   },
                   [first]() noexcept {
                       return raw_syscall(detail::FileDoorKey::make_<Syscall::openat>(), kAtCurrentDirectory, first,
                                          kReadOnly);
                   });
           })
        .and_then([&buffer](std::uint64_t descriptor) noexcept {
            return read_and_close(static_cast<int>(descriptor), buffer);
        });
}

}  // namespace foundation::os
