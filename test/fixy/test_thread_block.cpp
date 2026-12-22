// Tests of the block door of fixy/os/ThreadBlock.h.
//
// Each mint gives the block of a thread of its own, and the process ends as usual
// while these threads sleep.  The model checker of test/model/ runs its fibers on
// such blocks, and its tests read the thread-locals there.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadBlock.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {

using ::fixy::thread::ThreadBlock;
using ::fixy::thread::ThreadPointer;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr std::size_t kBlocks = 5;

void test_each_mint_gives_a_block_of_its_own() {
    ThreadBlock const own = ThreadBlock::of_calling_thread();
    ::fixy::FixedList<ThreadBlock, kBlocks> blocks{};
    for (std::size_t taken = 0; taken < kBlocks; ++taken) {
        ThreadBlock const block = ::fixy::thread::mint_thread_block(kTest).expect("the host starts a thread");
        CRUCIBLE_TEST_ASSERT(kTest, block.pointer() != ThreadPointer{0});
        CRUCIBLE_TEST_ASSERT(kTest, block != own);
        for (ThreadBlock const earlier : blocks)
            CRUCIBLE_TEST_ASSERT(kTest, block != earlier);
        static_cast<void>(blocks.append(block).expect("the list has room for each block"));
    }
    // The starts change no block of the caller.
    CRUCIBLE_TEST_ASSERT(kTest, ThreadBlock::of_calling_thread() == own);
    ::fixy::check::pass(kTest, "  each mint gives a block of its own\n");
}

}  // namespace

int main() {
    test_each_mint_gives_a_block_of_its_own();
    return 0;
}
