// Negative-compile test.  This file must fail to compile.
//
// The windows of a ViewMut live for the call of the body.  A body that gives the
// ViewMut of a window gives a borrow that names the brand of the frame, so the door
// does not take the body.
//
// Expected diagnostic: the overload of a result that leaves the frame, with its
// reason.

#include <foundation/AlignedBytes.h>

#include <cstdint>
#include <utility>

namespace {

struct FrameBrand final {};
using Bytes = ::foundation::core::ViewMut<std::uint8_t, FrameBrand>;
using Windows = ::foundation::core::FixedList<::foundation::ByteWindow, 1>;

[[maybe_unused]] void write_windows(Bytes bytes, Windows const& windows) noexcept {
    ::foundation::with_mut_windows<int>(std::move(bytes), windows, [](auto& views) noexcept {
        return views.take_last().expect("the list holds one view");
    });
}

}  // namespace

int main() { return 0; }
