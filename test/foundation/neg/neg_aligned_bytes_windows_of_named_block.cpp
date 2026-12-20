// A frame on the name of a block would leave the block with the caller while
// the body runs, so the body could open a second frame of its windows, and two
// ViewMuts of two brands would share bytes.  The frame door of the windows
// takes the block by move, so a call on the name of the block does not
// compile.  The door reads the body before it reads the block, so a body that
// calls the door on the name again would fail at its own line too: the body
// here makes no call.

#include <foundation/AlignedBytes.h>
#include <foundation/alloc/Layout.h>
#include <foundation/effects/Effect.h>

int main() {
    namespace core = ::foundation::core;
    auto block = ::foundation::mint_aligned_bytes_zeroed(::foundation::effects::testing::test().alloc,
                                                         ::foundation::alloc::BlockBytes<64>::constant<256>());
    core::FixedArray<::foundation::ByteWindow, 1> const source{
        ::foundation::ByteWindow{core::side_as<core::side::WindowStart>(core::ByteCount{0}),
                                 core::side_as<core::side::WindowLength>(core::ByteCount{252})}};
    auto const counted =
        ::foundation::with_mut_windows<int>(block, source, [](auto from) noexcept { return from.size(); });
    return counted.is_ok() ? 0 : 1;
}
