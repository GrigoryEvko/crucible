// The bodies of foundation/AlignedBytes.h that stand out of line: the finder of a refused
// window of a block, the clear of old bytes, and the question for the node of a block.  Only
// a refusal and a list of windows in no rising order reach the finder, and one function
// serves each element type.

#include <foundation/AlignedBytes.h>

#include <foundation/core/Choice.h>
#include <foundation/core/MemoryFacts.h>
#include <foundation/core/Region.h>
#include <foundation/os/MemoryLevel.h>
#include <foundation/os/NumaNode.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace foundation::detail {

core::Option<WindowRefusal> find_window_refusal_(core::View<std::uint8_t const> bytes,
                                                 core::View<ByteWindow const> windows, WindowElement element) noexcept {
    std::uintptr_t const first = __builtin_bit_cast(std::uintptr_t, first_of_(core::detail::BaseLayerRead{}, bytes));
    for (ByteWindow const& window : windows) {
        std::size_t const start = window.start().raw();
        std::size_t const length = window.length().raw();
        if (start > bytes.size() || length > bytes.size() - start) {
            return core::Option<WindowRefusal>::some(WindowRefusal::outside_block);
        }
        if (length % element.size.raw() != 0) {
            return core::Option<WindowRefusal>::some(WindowRefusal::partial_element);
        }
        if (((first + start) & (element.alignment.raw() - 1)) != 0) {
            return core::Option<WindowRefusal>::some(WindowRefusal::misaligned);
        }
    }
    // Each window is inside the bytes here, so no end wraps.
    std::size_t before = 0;
    for (ByteWindow const& later_window : windows) {
        for (ByteWindow const& early_window : windows.window(0, before).expect("each position is below the count")) {
            if (windows_overlap_(early_window, later_window)) {
                return core::Option<WindowRefusal>::some(WindowRefusal::overlap);
            }
        }
        ++before;
    }
    return core::none;
}

// The kernel gives an error for a page with no frame, and a host can refuse the query.  The
// answer is false then, so the caller takes a new block.
bool is_near_storage_(core::View<std::uint8_t const> storage) noexcept {
    CRUCIBLE_LET_ELSE(here, os::current_node().ok(), false);
    CRUCIBLE_LET_ELSE(there, os::node_of_first_page(storage).ok(), false);
    return here == there;
}

// The owner takes the bytes next, so the stores pass the caches only from the start of a clear
// on (foundation/os/MemoryLevel.h).  That start is later than the one of a copy, which a fill
// with no store fact takes.
void clear_old_content_(core::View<std::uint8_t> bytes) noexcept {
    if (bytes.size() < os::memory_clear_bytes()) {
        core::fill(bytes, std::uint8_t{0}, core::through_caches);
    } else {
        core::fill(bytes, std::uint8_t{0}, core::past_caches);
    }
}

}  // namespace foundation::detail
