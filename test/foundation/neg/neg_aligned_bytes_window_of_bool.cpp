// Negative-compile test.  This file must fail to compile.
//
// The bytes of a block hold the values that fill or write gave them, and no
// bool wrote them.  A window of bool would read the byte 7 as a bool, which
// the type does not have, so the element of a window holds a value for each
// bit pattern (BitValid), and a bool binds to the deleted overload.

#include <foundation/AlignedBytes.h>
#include <foundation/alloc/Layout.h>
#include <foundation/effects/Effect.h>

int main() {
    namespace core = ::foundation::core;
    auto block = ::foundation::mint_aligned_bytes(
                     ::foundation::effects::testing::test().alloc,
                     ::foundation::alloc::mint_layout(core::ByteCount{64}, ::foundation::alloc::Alignment{64})
                         .expect("the fixture gives a layout"))
                     .fill(std::uint8_t{7});
    ::foundation::ByteWindow const first{core::side_as<core::side::WindowStart>(core::ByteCount{0}),
                                         core::side_as<core::side::WindowLength>(core::ByteCount{8})};
    core::FixedArray<::foundation::ByteWindow, 1> const windows{first};
    auto done = ::foundation::with_mut_windows<bool>(std::move(block), windows, [](auto) noexcept {});
    return done.size() == 2 ? 0 : 1;
}
