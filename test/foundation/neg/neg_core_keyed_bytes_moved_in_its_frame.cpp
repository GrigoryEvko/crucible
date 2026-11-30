// A body of a frame of the windows of a keyed block reaches the block by a
// name.  A move out of that name, or a second frame of its windows, would end
// or alias the bytes under the ViewMuts of the frame.  The gate of the door
// refuses a body that reaches the block.

#include <foundation/AlignedBytes.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/effects/Effect.h>

int main() {
    namespace core = ::foundation::core;
    auto block =
        core::mint_keyed(::foundation::keyed_bytes_owner,
                         ::foundation::mint_aligned_bytes_zeroed(
                             ::foundation::effects::testing::test().alloc,
                             ::foundation::alloc::mint_layout(core::ByteCount{64}, ::foundation::alloc::Alignment{64})
                                 .expect("the fixture gives a layout")));
    core::FixedArray<::foundation::ByteWindow, 1> const windows{
        ::foundation::ByteWindow{core::side_as<core::side::WindowStart>(core::ByteCount{0}),
                                 core::side_as<core::side::WindowLength>(core::ByteCount{64})}};
    auto const written = block.with_mut_windows<int>(windows, [&named = block](auto view) noexcept {
        for (int& element : view)
            element = 1;
        return named.size() == 64;
    });
    return written.is_ok() ? 0 : 1;
}
