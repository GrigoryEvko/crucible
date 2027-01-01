// The door of foundation/os/CacheLines.h: the write of the lines of a run to the memory changes no
// byte of the run and none beside it, for each place of the two ends in a line.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Convert.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/CacheLines.h>

#include <cstdint>

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr uint64_t kBytes = 1024;

[[nodiscard]] uint8_t byte_at(uint64_t position, uint64_t round) noexcept {
    return ::foundation::core::wrapping_narrow<uint8_t>(position * 31 + round * 7 + 1);
}

void test_each_byte_stays() {
    ::foundation::os::LineEvictor const evictor{};
    alignas(64)::fixy::FixedArray<uint8_t, kBytes> bytes{};
    uint64_t round = 0;
    for (uint64_t first = 0; first < 130; first += 13) {
        for (uint64_t count = 0; count < kBytes - first; count = count * 2 + 1) {
            ++round;
            for (auto const position : bytes.indices())
                bytes.set(position, byte_at(position.raw(), round));
            evictor.evict(bytes.view().window(first, count).expect("the run lies in the array"));
            for (auto const position : bytes.indices())
                CRUCIBLE_TEST_ASSERT(kTest, bytes.at(position) == byte_at(position.raw(), round));
        }
    }
    ::fixy::check::pass(kTest, "  each byte of a run and beside it keeps its value: PASSED\n");
}

}  // namespace

int main() {
    test_each_byte_stays();
    ::fixy::check::pass(kTest, "test_os_cache_lines: ALL PASSED\n");
    return 0;
}
