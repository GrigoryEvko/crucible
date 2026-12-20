// Two threads that copy into one block with no order, through the memmove of
// the base.
//
// The memmove of a program of the base is the hidden symbol of
// src/foundation/os/Memory.cpp, which wins over the interceptor of
// ThreadSanitizer.  Each access of its forms carries the check of the build.
// The two threads of this program each copy 64 bytes into the same block,
// with no order between them.  ThreadSanitizer must report a data race whose
// first frame is in the form of the base, and not in libtsan.  Each body
// holds the two addresses as integers, which a body beside the caller can
// hold, and the copy runs in an opt-out region of the class PROBE.
// test/fixy/CMakeLists.txt registers the program only in a build with
// ThreadSanitizer, and the test passes only on that text.

#include <fixy/os/ThreadTasks.h>
#include <foundation/AlignedBytes.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;
using Count = ::fixy::thread::BesideCount<2>;
using Bytes = ::foundation::alloc::BlockBytes<1>;

// The count through a call that the optimizer cannot read, so each copy
// calls memmove with a count that is not constant.
[[gnu::noipa, nodiscard]] std::size_t opaque_count(std::size_t count) noexcept { return count; }

}  // namespace

int main() {
    eff::Alloc const alloc = eff::testing::test().alloc;
    ::foundation::AlignedBytes<1> source =
        ::foundation::mint_aligned_bytes(alloc, Bytes::template constant<128>()).fill(std::uint8_t{1});
    ::foundation::AlignedBytes<1> target =
        ::foundation::mint_aligned_bytes(alloc, Bytes::template constant<64>()).fill(std::uint8_t{0});
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[memmove-write-race]: two raw copies into one block with no order test the check of the memory forms under ThreadSanitizer")
    std::uintptr_t const to = __builtin_bit_cast(std::uintptr_t, ::foundation::core::foreign_first(target.view()));
    std::uintptr_t const from = __builtin_bit_cast(std::uintptr_t, ::foundation::core::foreign_first(source.view()));
    ::fixy::thread::run_beside_each(
        StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, Count::check(2).expect("two threads"),
        [to, from](::fixy::thread::BesideIndex index) noexcept {
            __builtin_memmove(__builtin_bit_cast(std::uint8_t*, to),
                              __builtin_bit_cast(std::uint8_t const*, from + 64 * index.raw()), opaque_count(64));
        },
        []() noexcept {})
        .expect("the door starts the threads");
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    ::foundation::core::report(::foundation::core::Sink::Out, "the two copies gave no report\n");
    return 0;
}
