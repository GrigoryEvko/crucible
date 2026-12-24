// The take of cache lines of foundation/core/OwnLines.h.
//
// The take changes no byte of a range, whatever its first byte and its length are.  Each
// range is the whole of a heap block or a part of it, so the default preset reports an
// access outside the range of a whole block.

#include <foundation/core/OwnLines.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

[[nodiscard]] constexpr std::uint8_t byte_at(std::size_t position) noexcept {
    return ::fixy::wrapping_narrow<std::uint8_t>(position * 7 + 1);
}

// Takes the lines of the part of a block, and reads each byte of the block back.
[[nodiscard]] bool keeps_its_bytes(std::size_t bytes, std::size_t first, std::size_t count) noexcept {
    auto block = ::fixy::mint_heap_array_with<std::uint8_t>(
        ::foundation::effects::testing::test().alloc,
        ::fixy::HeapCount<std::uint8_t>::check(bytes).expect("a block of some hundred bytes"),
        [](std::size_t position) noexcept { return byte_at(position); });
    block = ::fixy::with_mut(std::move(block), [first, count](auto run) noexcept {
        ::foundation::core::own_lines(
            ::fixy::take_window(std::move(run), first, count).expect("the part lies in the block"));
    });
    std::size_t position = 0;
    for (std::uint8_t const byte : block.view())
        if (byte != byte_at(position++)) return false;
    return position == bytes;
}

void test_whole_blocks() {
    for (std::size_t bytes = 1; bytes <= 300; ++bytes)
        CRUCIBLE_TEST_ASSERT(kTest, keeps_its_bytes(bytes, 0, bytes));
    ::fixy::check::pass(kTest, "the take of a whole block changes no byte\n");
}

void test_parts_of_a_block() {
    for (std::size_t first = 0; first < 70; ++first)
        for (std::size_t count = 0; count <= 130; count += 5)
            CRUCIBLE_TEST_ASSERT(kTest, keeps_its_bytes(200, first, count));
    ::fixy::check::pass(kTest, "the take of a part of a block changes no byte\n");
}

}  // namespace

int main() {
    test_whole_blocks();
    test_parts_of_a_block();
    return 0;
}
