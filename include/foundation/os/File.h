#pragma once

// The file door of the base: a read of one file into a buffer of the caller.
//
// read_file opens the file at its path, reads it from its start until the end
// of the file or a full buffer, and closes it.  On a kernel with
// OPENAT2_REGULAR (7.2), the open is openat2 with that flag, so a path that
// names no regular file gives eftype in the open, and the read of a FIFO with
// no writer does not wait.  On an older kernel, the open is openat, and the
// read of such a FIFO waits for its writer.  The release comes from the
// start-up check of foundation/os/KernelFloor.h, at the priority 101 of the
// constructors.  A read that runs before that check, in a constructor of a
// priority of 101 or less, reads no release and opens with openat.  No descriptor
// leaves the door, so no caller can leak one or close one twice.  A read that
// a signal interrupts is issued again, and each other error of the kernel is
// the error of the Result.  The door is for a small file, such as a file of
// /proc or /sys, which the kernel makes at the read.
//
// The door takes the tags IO and Block of foundation/core/IoTag.h, because
// the read goes outside the process and the read can wait in the kernel.
// Only a context gives the tags, so a body whose context row has no IO reads
// no file through this door.
//
// The two forms take a mutable region of the Region family.  The View form
// gives the count of the characters that it read, and the FixedText form sets
// the count of the text.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  The door file
// is src/foundation/os/File.cpp, which issues raw_syscall.

#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FlagAdmitted.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/PathText.h>

#include <cstddef>

namespace foundation::os {

// The open word that asks the kernel for a regular file only
// (OPENAT2_REGULAR): the admitted arm of the row open_regular_only.  Only a
// kernel that has the word takes it, so the word takes the proof of the row.
// A door of an open picks its arm with mint_flag_admitted on the running
// kernel, whose release the start-up check read once in the process.
[[nodiscard]] constexpr auto regular_only_word(OpenHowFlags word,
                                               FlagAdmitted<KernelFlag::open_regular_only> const& regular) noexcept
    -> OpenHowFlags;

}  // namespace foundation::os

// The door to the word with kOpenat2Regular (foundation/os/OpenFlags.h): only
// regular_only_word, with the proof of the row, reaches it.
class foundation::os::RegularOnlyDoor final : ::foundation::NoObject<RegularOnlyDoor> {
    friend constexpr auto regular_only_word(OpenHowFlags word,
                                            FlagAdmitted<KernelFlag::open_regular_only> const& regular) noexcept
        -> OpenHowFlags;

    [[nodiscard]] static constexpr OpenHowFlags with_regular_only_(OpenHowFlags word) noexcept {
        return word.with_regular_only_();
    }
};

namespace foundation::os {

constexpr auto regular_only_word(OpenHowFlags word,
                                 FlagAdmitted<KernelFlag::open_regular_only> const& /*regular*/) noexcept
    -> OpenHowFlags {
    return RegularOnlyDoor::with_regular_only_(word);
}

namespace detail {

// The read with no tag, which the door read_file below calls.  The base also
// calls it with no tag where no context exists:
// the start-up hook of src/foundation/os/Auxiliary.cpp, the start-up check of
// the null page of src/foundation/os/NullPage.cpp, the check of a
// debugger on the fatal path of src/foundation/Platform.cpp, the read of
// the limit in a child before its exec in src/foundation/os/ChildProcess.cpp,
// the read of the steal share of /proc/stat in the start-up hook of
// src/fixy/os/SpinBudget.cpp, and the read of the CPU limit in
// src/fixy/os/Cgroup.cpp at the first mint of a conversation.
[[nodiscard]] core::Result<std::size_t, Errno> read_file_floor_(AbsoluteCText path, core::View<char> buffer) noexcept;

// The read with no tag into TEXT.  The text then holds the characters read.
// On an error, the text holds no character.
template <std::size_t Capacity>
[[nodiscard]] core::Result<core::Unit, Errno> read_file_floor_(AbsoluteCText path,
                                                               core::FixedText<Capacity>& text) noexcept {
    text.clear();
    core::View<char> const buffer = core::detail::buffer_of_text_(text);
    // The arm of the count writes the size of the text of the caller, so the
    // read is a match and not a map.
    using Read = core::Result<core::Unit, Errno>;
    return read_file_floor_(path, buffer)
        .match(
            [&text](std::size_t count) noexcept -> Read {
                core::detail::text_resize_(text, count);
                return core::Unit{};
            },
            [](Errno error) noexcept -> Read { return core::err(error); });
}

}  // namespace detail

// Reads the file PATH from its start into BUFFER, until the end of the file
// or a full buffer.  The value is the count of the characters read.  The path
// is absolute, so the open reads no current directory.
[[nodiscard]] inline core::Result<std::size_t, Errno> read_file(core::IO, core::Block, AbsoluteCText path,
                                                                core::View<char> buffer) noexcept {
    return detail::read_file_floor_(path, buffer);
}

// Reads the file PATH from its start into TEXT, until the end of the file or
// Capacity characters.  The text then holds the characters read.  On an
// error, the text holds no character.
template <std::size_t Capacity>
[[nodiscard]] core::Result<core::Unit, Errno> read_file(core::IO, core::Block, AbsoluteCText path,
                                                        core::FixedText<Capacity>& text) noexcept {
    return detail::read_file_floor_(path, text);
}

}  // namespace foundation::os
