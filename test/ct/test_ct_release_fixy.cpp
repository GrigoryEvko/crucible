// The clear of a heap block that holds a secret, before the block goes back.
//
// The link gives each call of free to __wrap_free (--wrap=free), so the test
// reads a block after the release door and before the allocator.  A Secret
// clears its own value at its end.  So each block also holds a plain word,
// which only the clear of the whole block clears (clear_ended_ of
// foundation/core/Storage.h, release_array_elements_ of
// foundation/core/Array.h).
//
// The control clears its block with plain stores and calls free itself.  GCC
// knows free, and it removes those stores.  GCC does not know the doors of the
// base, so it keeps each clear before them, also with no asm statement.  The
// asm statement of zeroize_storage_ holds the clear when GCC sees the body of
// a door.  A door that calls no free gives no block, and the test then fails.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Secret.h>
#include <fixy/check/Check.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace core = ::foundation::core;

inline constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
inline constexpr std::size_t kElements = 4;

struct KeyRecord {
    ::fixy::Secret<std::uint64_t> key = ::fixy::mint_secret<std::uint64_t>(0x99AABBCCDDEEFF00U);
    std::uint64_t plain = 0x1122334455667788U;
};

// The size of the next block to read, the count of the blocks that the test
// read, and the bytes of the last one that are not zero.
struct Released {
    std::size_t watched = 0;
    std::size_t blocks = 0;
    std::size_t live_bytes = 0;
};
constinit Released g_released{};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[block-that-free-gets]: the linker gives each call of free to the test, which reads the raw bytes of the block before the allocator gets it")

extern "C" void __real_free(void* block) noexcept;
extern "C" void __wrap_free(void* block) noexcept;
void __wrap_free(void* block) noexcept {
    auto const* const bytes = static_cast<unsigned char const*>(block);
    for (std::size_t at = 0; at < g_released.watched; ++at)
        g_released.live_bytes += bytes[at] != 0 ? 1U : 0U;
    g_released.blocks += g_released.watched != 0 ? 1U : 0U;
    g_released.watched = 0;
    __real_free(block);
}

namespace {

[[gnu::noinline]] void release_with_plain_clear() noexcept {
    auto* const bytes = static_cast<unsigned char*>(__builtin_malloc(sizeof(KeyRecord)));
    if (bytes == nullptr) ::fixy::fatal("the allocator gave no block");
    for (std::size_t at = 0; at < sizeof(KeyRecord); ++at)
        bytes[at] = 0x5A;
    asm volatile("" : : "r"(bytes) : "memory");
    for (std::size_t at = 0; at < sizeof(KeyRecord); ++at)
        bytes[at] = 0;
    __builtin_free(bytes);
}

// Runs one release and gives what reached free.  GCC knows that free writes no
// variable of the program, so the barrier makes it read the counts again.
template <void (&Release)() noexcept>
[[nodiscard]] Released observe(std::size_t bytes) noexcept {
    g_released = Released{.watched = bytes};
    Release();
    asm volatile("" : : : "memory");
    return g_released;
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

[[gnu::noinline]] void release_box() noexcept {
    core::Box<KeyRecord> const box = core::mint_box<KeyRecord>(::foundation::effects::testing::test().alloc);
}

// The object of the Box ends when the Hole takes its storage, so no later door
// knows that the storage held a secret.
[[gnu::noinline]] void release_box_through_a_hole() noexcept {
    core::Box<KeyRecord> box = core::mint_box<KeyRecord>(::foundation::effects::testing::test().alloc);
    core::mint_hole(std::move(box)).consume();
}

[[gnu::noinline]] void release_array() noexcept {
    core::HeapArray<KeyRecord> const records = core::mint_heap_array_with<KeyRecord>(
        ::foundation::effects::testing::test().alloc, core::HeapCount<KeyRecord>::constant<kElements>(),
        [](std::size_t) noexcept { return KeyRecord{}; });
}

}  // namespace

int main() {
    ::fixy::check::run_counted_checks(kTest, "ct_release", [](::fixy::check::Tally& tally) noexcept {
        Released const control = observe<release_with_plain_clear>(sizeof(KeyRecord));
        CRUCIBLE_TEST_EXPECT(tally, control.blocks == 1 && control.live_bytes != 0);
        Released const box = observe<release_box>(sizeof(KeyRecord));
        CRUCIBLE_TEST_EXPECT(tally, box.blocks == 1 && box.live_bytes == 0);
        Released const hole = observe<release_box_through_a_hole>(sizeof(KeyRecord));
        CRUCIBLE_TEST_EXPECT(tally, hole.blocks == 1 && hole.live_bytes == 0);
        Released const records = observe<release_array>(kElements * sizeof(KeyRecord));
        CRUCIBLE_TEST_EXPECT(tally, records.blocks == 1 && records.live_bytes == 0);
    });
    ::fixy::check::pass(kTest, "test_ct_release_fixy: all PASSED\n");
    return 0;
}
