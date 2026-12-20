// as_ref of an Option of a block would give a Ref that outlives each read of
// the state of the block: an assignment of the Option then gives back the
// storage of the block that the Ref names.  An emptied Option has no as_ref.

#include <foundation/AlignedBytes.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

namespace fc = ::foundation::core;

int main() {
    fc::Option<::foundation::AlignedBytes<64>> held =
        fc::Option<::foundation::AlignedBytes<64>>::some(::foundation::mint_aligned_bytes_zeroed(
            ::foundation::effects::testing::test().alloc, ::foundation::alloc::BlockBytes<64>::constant<64>()));
    auto const borrowed = fc::as_ref(held);
    held = fc::none;
    return borrowed.is_some() ? 1 : 0;
}
