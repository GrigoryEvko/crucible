// The finder of a refused window of a block (foundation/AlignedBytes.h).  Only a
// refusal and a list of windows in no rising order reach it, so it stands out
// of line, and one function serves each element type.

#include <foundation/AlignedBytes.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>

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

}  // namespace foundation::detail
