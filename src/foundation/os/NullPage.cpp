// The door of foundation/os/NullPage.h: the parse of the host setting
// vm.mmap_min_addr and the start-up check that refuses a host whose setting
// is below the null page of foundation/Platform.h.

#include <foundation/os/NullPage.h>

#include <foundation/Platform.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/os/File.h>
#include <foundation/os/KernelFloor.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace {

// The digits of a text of the setting: the text with no newline at its end.
[[nodiscard]] core::TextView digits_of_setting(core::TextView text) noexcept {
    std::size_t const size = text.size();
    bool const ends_in_newline = size != 0 && text.suffix_after(size - 1) == core::TextView{"\n"};
    return ends_in_newline ? text.prefix_up_to(size - 1) : text;
}

}  // namespace

NullPageVerdict judge_lowest_map_address(core::TextView text) noexcept {
    return core::parse<std::uint64_t>(digits_of_setting(text))
        .match(
            [](std::uint64_t lowest) noexcept {
                return lowest >= ::foundation::null_page_bytes ? NullPageVerdict::guarded : NullPageVerdict::too_low;
            },
            [](core::ParseError) noexcept { return NullPageVerdict::unreadable; });
}

namespace {

// The bytes of the read of the setting: the digits of a number of 64 bits
// and the newline, with room to spare.
constexpr std::size_t kSettingCapacity = 32;

}  // namespace

// The check runs in the start-up check of the kernel floor, after it admits
// the kernel, so the raw calls of the read run on a kernel that the check
// admitted, and no code of the program reads a moved owner before the check.
void detail::refuse_a_mapped_null_page_() noexcept {
    core::FixedText<kSettingCapacity> setting{};
    bool const is_read = detail::read_file_floor_("/proc/sys/vm/mmap_min_addr", setting).is_ok();
    NullPageVerdict const verdict = is_read ? judge_lowest_map_address(setting.view()) : NullPageVerdict::unreadable;
    if (verdict == NullPageVerdict::guarded) return;
    if (verdict == NullPageVerdict::too_low) {
        core::fatal("the host setting vm.mmap_min_addr in /proc/sys/vm/mmap_min_addr is {}, below {} bytes.  The base "
                    "needs the page at the address zero unmapped, because it reads that page as the guard of a moved "
                    "owner, and on this host a process can map it.  Raise the setting to {} or more",
                    digits_of_setting(setting.view()), ::foundation::null_page_bytes, ::foundation::null_page_bytes);
    }
    core::fatal("the start-up check reads no number from /proc/sys/vm/mmap_min_addr, the host setting "
                "vm.mmap_min_addr.  The base needs the page at the address zero unmapped, because it reads that page "
                "as the guard of a moved owner, and only the setting proves that no process maps it");
}

}  // namespace foundation::os
