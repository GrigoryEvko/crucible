// Two threads that copy into one block with no order, from cold code.
//
// GCC compiles cold code for size.  On x86_64 it can expand a copy of a
// count that is not constant there into rep movsb, whose accesses
// ThreadSanitizer does not see, so a race through such a copy gives no
// report.  A build with a sanitizer makes the copy a call of the memcpy of
// the base (-mstringop-strategy=libcall of CMakeLists.txt), and each access
// of its forms carries the check of the build.  The two threads of this
// program each copy 64 bytes into the same block through one cold function,
// with no order between them.  ThreadSanitizer must report a data race whose
// first frame is in the form of the base.  test/fixy/CMakeLists.txt
// registers the program only in a build with ThreadSanitizer, and the test
// passes only on that text.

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

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[cold-copy-write-race]: two raw copies of cold code into one block with no order test that ThreadSanitizer sees each copy")

// A copy of a count that the optimizer cannot read, in cold code.  Each body
// holds the two addresses as integers, which a body beside the caller can
// hold.
[[gnu::cold, gnu::noipa]] void copy_in_cold_code(std::uintptr_t to, std::uintptr_t from, std::size_t count) noexcept {
    __builtin_memcpy(__builtin_bit_cast(std::uint8_t*, to), __builtin_bit_cast(std::uint8_t const*, from), count);
}

[[nodiscard]] std::uintptr_t address_of(::foundation::core::View<std::uint8_t> block) noexcept {
    return __builtin_bit_cast(std::uintptr_t, ::foundation::core::foreign_first(block));
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace

int main() {
    eff::Alloc const alloc = eff::testing::test().alloc;
    ::foundation::AlignedBytes<1> source =
        ::foundation::mint_aligned_bytes(alloc, Bytes::template constant<128>()).fill(std::uint8_t{1});
    ::foundation::AlignedBytes<1> target =
        ::foundation::mint_aligned_bytes(alloc, Bytes::template constant<64>()).fill(std::uint8_t{0});
    std::uintptr_t const to = address_of(target.view());
    std::uintptr_t const from = address_of(source.view());
    ::fixy::thread::run_beside_each(
        StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, Count::check(2).expect("two threads"),
        [to, from](::fixy::thread::BesideIndex index) noexcept { copy_in_cold_code(to, from + 64 * index.raw(), 64); },
        []() noexcept {})
        .expect("the door starts the threads");
    ::foundation::core::report(::foundation::core::Sink::Out, "the two copies of cold code gave no report\n");
    return 0;
}
