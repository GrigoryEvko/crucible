// Negative-compile test.  This file must fail to compile.
//
// A door of the windows of a ViewMut that left the ViewMut with its caller would give
// the bytes a second writer: the body writes a window, and the caller still has the
// whole run.  The door takes the ViewMut by move, so a call on its name does not
// compile.
//
// Expected diagnostic: the overload of a named ViewMut, with its reason.

#include <foundation/AlignedBytes.h>

#include <cstdint>

namespace {

struct FrameBrand final {};
using Bytes = ::foundation::core::ViewMut<std::uint8_t, FrameBrand>;
using Windows = ::foundation::core::FixedList<::foundation::ByteWindow, 1>;

[[maybe_unused]] void write_windows(Bytes bytes, Windows const& windows) noexcept {
    ::foundation::with_mut_windows<int>(bytes, windows, [](auto&) noexcept {});
}

}  // namespace

int main() { return 0; }
