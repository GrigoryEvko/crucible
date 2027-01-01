// A run of one item goes into a content by put_run of fixy/concurrent/ChunkLoop.h.
//
// The array of the run has one item, so the compiler knows its end.  A store with a branch for a run that
// wraps at the end of the cells reads past that array in the branch, and an optimized build then ends with
// -Warray-bounds.  put_run cuts each run at the end of the chunk, so no such branch is necessary.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ChunkLoop.h>

#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "slot_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// An item of Count words.
template <std::size_t Count>
struct Words final {
    ::fixy::FixedArray<std::uint64_t, Count> words{};
};

// The count of the items, which the compiler does not know.
[[nodiscard, gnu::noipa]] std::uint64_t read_count() noexcept { return 1000; }

template <std::size_t Count>
void pass_runs_of_one_item() noexcept {
    using Item = Words<Count>;
    using Shape = c::ChunksOf<Item, c::ChunkBytes{10000}, c::MostChunks{64}>;
    ::slot_rig::WorkerCtx const ctx{eff::testing::bg()};
    std::uint64_t const count = read_count();
    static_cast<void>(c::mint_chunk_loop<Shape>(c::HostFacts{.l2_bytes = 320000}, [&ctx, count](auto&, auto writer,
                                                                                                auto reader) noexcept {
        bool const is_passed = writer
                                   .write_content(ctx,
                                                  [count](auto& sink) noexcept {
                                                      for (std::uint64_t position = 0; position < count; ++position) {
                                                          Item item{};
                                                          item.words.fill(position);
                                                          ::fixy::FixedArray<Item, 1> const run{item};
                                                          static_cast<void>(sink.put_run(run.view()));
                                                      }
                                                  })
                                   .template is<c::ContentPassed>();
        std::uint64_t seen = 0;
        bool is_same = true;
        static_cast<void>(reader.read_content(ctx, [&seen, &is_same](::fixy::View<Item const> part) noexcept {
            for (Item const& item : part)
                is_same = is_same && item.words.at(::fixy::index<0>()) == seen++;
        }));
        CRUCIBLE_TEST_ASSERT(kTest, is_passed && is_same && seen == count);
        static_cast<void>(std::move(writer).close(ctx));
        static_cast<void>(std::move(reader).close(ctx));
    }));
}

}  // namespace

int main() {
    pass_runs_of_one_item<1>();
    pass_runs_of_one_item<3>();
    pass_runs_of_one_item<12>();
    ::fixy::check::pass(kTest, "test_chunk_loop_short_run: PASSED\n");
    return 0;
}
