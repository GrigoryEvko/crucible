#pragma once

// The start-up check of the null page (the null page of
// foundation/Platform.h).
//
// The host setting vm.mmap_min_addr is the lowest address that a process can
// map.  The read doors of a Box and of a ViewMut of a fixed extent test no
// address for an object in the first null_page_bytes bytes, because a read
// there faults.  A host whose setting is below null_page_bytes lets a process
// with the rights to map page zero map that page, and such a read would then
// pass with no fault.
//
// The check, detail::refuse_a_mapped_null_page_ of foundation/os/KernelFloor.h,
// reads /proc/sys/vm/mmap_min_addr one time.  The start-up check of the
// kernel floor calls it after it admits the kernel, in the first start step
// kernel_floor of foundation/StartOrder.h.  So it runs before main and
// before each other start step and constructor, in each program and each
// shared library that links the raw primitive of foundation/os/Syscall.h.
// The read takes no tag, through the read of foundation/os/File.h with no
// tag, because no context exists before main.  A setting below
// null_page_bytes, and a file that the check cannot read or parse, end the
// process with a message on standard error that names the file and the
// setting.  The check holds no state, so the doors pay nothing at run time.
//
// judge_lowest_map_address is the parse of the text of the file, so a test
// feeds it crafted text.

#include <foundation/core/Text.h>

#include <cstdint>

namespace foundation::os {

// The verdict of the start-up check for one text of the setting.
enum class NullPageVerdict : std::uint8_t {
    // The setting is null_page_bytes or more, so no process maps the page.
    guarded,
    // The setting is below null_page_bytes.
    too_low,
    // The text holds no decimal number of 64 bits.
    unreadable,
};

// The verdict for TEXT, the text of /proc/sys/vm/mmap_min_addr: decimal
// digits and one newline at the end.  A text with no newline at the end
// reads as its digits.  An empty text, a character that is no digit, and a
// number that does not fit in 64 bits give unreadable.  Complexity: linear
// in the size of the text.
[[nodiscard]] NullPageVerdict judge_lowest_map_address(core::TextView text) noexcept;

}  // namespace foundation::os
