// The memory of a loop of chunks of fixy/concurrent/ChunkLoop.h is its chunks, and not its contents.
//
// The test runs in a child whose address space can grow by 1 GiB.  A block for a whole content of
// 1.5 GiB does not fit there, which is the control.  The same content goes through a loop of 32 chunks of
// 64 KiB, which hold 2 MiB, and each part arrives in its order.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ChunkLoop.h>

#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "../foundation/limited_child.h"
#include "slot_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::slot_rig::WorkerCtx;

using Item = std::uint64_t;
using Items = ::fixy::View<Item const>;
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

using Shape = c::ChunksOf<Item, c::ChunkBytes{std::size_t{64} << 10}, c::MostChunks{64}>;
constexpr c::HostFacts kHost{.l2_bytes = std::size_t{1} << 20};
constexpr std::size_t kRunItems = 4096;
constexpr std::size_t kRuns = ((std::size_t{3} << 29) / sizeof(Item)) / kRunItems;

// Each run holds its number in each item, so the look at the first and at the last item of a part
// finds a part that is lost, that comes two times or that the writer fills while the reader reads it.
template <class Writer>
void write_the_content(WorkerCtx const& ctx, Writer& writer) noexcept {
    bool const is_passed = writer
                               .write_content(ctx,
                                              [](auto& sink) noexcept {
                                                  for (Item run = 0; run < kRuns; ++run) {
                                                      ::fixy::FixedArray<Item, kRunItems> items{};
                                                      items.fill(run);
                                                      if (!sink.put_run(items.view())) return;
                                                  }
                                              })
                               .template is<c::ContentPassed>();
    CRUCIBLE_TEST_ASSERT(kTest, is_passed);
}

// True when the first or the last item of a part is there and holds the number.
template <class Found>
[[nodiscard]] bool holds(Found const& item, Item number) noexcept {
    return item.match([number](auto found) noexcept { return *found == number; }, []() noexcept { return false; });
}

void pass_a_content_past_the_limit() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::try_mint_heap_array_zeroed<Item>(
                                    eff::testing::test().alloc, ::fixy::ElementCount{kRuns * kRunItems})
                                    .is_err());
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(c::mint_chunk_loop<Shape>(kHost, [&ctx](auto& loop, auto writer, auto reader) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, loop.limit() == 32);
        ::slot_rig::run_two_sides(
            ctx,
            [own = std::move(reader)](auto const& own_ctx) mutable noexcept {
                std::size_t seen = 0;
                bool is_same = true;
                bool const is_whole = own.read_content(own_ctx,
                                                       [&seen, &is_same](Items part) noexcept {
                                                           is_same = is_same && holds(part.first(), seen / kRunItems);
                                                           seen += part.size();
                                                           is_same =
                                                               is_same && holds(part.last(), (seen - 1) / kRunItems);
                                                       })
                                          .template is<c::ContentWhole>();
                CRUCIBLE_TEST_ASSERT(kTest, is_whole && is_same && seen == kRuns * kRunItems);
                static_cast<void>(std::move(own).close(own_ctx));
            },
            [&ctx, own = std::move(writer)]() mutable noexcept {
                write_the_content(ctx, own);
                static_cast<void>(std::move(own).close(ctx));
            });
    }));
}

}  // namespace

int main() {
    crucible::test::require_clean_exit(kTest, crucible::test::run_under_limit(kTest, pass_a_content_past_the_limit));
    ::fixy::check::pass(kTest, "test_chunk_loop_memory: PASSED\n");
    return 0;
}
