// Prints, for each size class with a slot below 4 KiB, the offset in its page
// of the first block that the program takes from the allocator of the base.
// check_heap_pad.cmake runs it with no heap pad and with two pads, and compares
// the lines.  The program links the hook of the pad through output_digest
// (src/fixy/check/Digest.cpp).

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RawHeap.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

int main() {
    namespace alloc = ::foundation::alloc;
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    alloc::HeapState& heap = alloc::claim_thread_heap(::foundation::effects::testing::test().alloc);
    for (alloc::SizeClassKey const key : ::fixy::IndexRange<alloc::kSizeClassCount>{}) {
        alloc::SizeClass const size_class = alloc::SizeClass::of_key(key);
        if (alloc::slot_bytes(size_class).raw() >= 4096) break;
        alloc::AddressWord const block =
            ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(), heap, size_class);
        ::fixy::report(::fixy::Sink::Out, "class {} offset {}\n", key.raw() + 1,
                       static_cast<std::uint64_t>(block) & 4095u);
    }
    ::fixy::check::output_digest(test, ::fixy::TextView{"no output"}, ::fixy::check::OutputDigest{0});
    return 0;
}
