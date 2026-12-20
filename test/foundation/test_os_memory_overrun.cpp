// A copy past the end of a block through the memmove of the base.
//
// The memmove of a program of the base is the hidden symbol of
// src/foundation/os/Memory.cpp, which wins over the interceptor of
// AddressSanitizer.  Each access of its forms carries the check of the
// build.  This program copies 17 bytes of a block of 16 bytes through
// memmove, with a count that is not constant.  The read past the block must
// end the process with a report whose first frame is in this program, the
// form of the base, and not in libasan.  The read is an unaligned load of 16
// bytes that crosses into the red zone, which ASan names a heap buffer
// overflow or an unknown crash.
// test/foundation/CMakeLists.txt registers the program only in a build with
// AddressSanitizer, and the test passes only on that text.

#include <foundation/AlignedBytes.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

// The count through a call that the optimizer cannot read, so the copy calls
// memmove with a count that is not constant.
[[gnu::noipa, nodiscard]] std::size_t opaque_count(std::size_t count) noexcept { return count; }

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    // A block of the alignment 1 takes the storage of its count and no byte
    // more, so the byte past it is in the red zone of the allocator.
    using Bytes = ::foundation::alloc::BlockBytes<1>;
    ::foundation::AlignedBytes<1> source =
        ::foundation::mint_aligned_bytes(alloc, Bytes::template constant<16>()).fill(std::uint8_t{1});
    ::foundation::AlignedBytes<1> target =
        ::foundation::mint_aligned_bytes(alloc, Bytes::template constant<64>()).fill(std::uint8_t{0});
    std::size_t const count = opaque_count(17);
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[memmove-read-past-block]: a raw copy past a block tests the check of the memory forms under AddressSanitizer")
    __builtin_memmove(::foundation::core::foreign_first(target.view()),
                      ::foundation::core::foreign_first(source.view()), count);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    ::foundation::core::report(::foundation::core::Sink::Out, "the copy past the block gave no report\n");
    return 0;
}
