// The owners of the base that go on when the host refuses a block.
//
// The program links with a wrapper of each door through which these owners ask for memory: the take of the heap that can
// refuse, its second request, and the commit of reserved pages.  A case names one request, and the wrappers refuse it.
//
//   - A refused MaskedArray starts no element, and the next take gives the array.
//   - Columns in runs give the AllocError of each refused column.  Then no init and no after_run ran, and the columns before
//     the refused one went back to the heap.
//   - A ChunkQueue agrees with an oracle while the host refuses requests at random.  A refused append, and a refused take of
//     the blocks of a cut, leave each row as it was, and the same call works when the host has memory.
//   - A BumpArena that took its first block early asks the heap for nothing while the objects fit in that block, each with
//     the bytes that its alignment skips.  A refused first block leaves the arena with no block, and the arena asks again.
//     The same holds for the take of a thread that fills the block now, at a slot and at a block of more than 2 MiB.
//   - An EpochArena asks for the bytes of the run alone when the host refuses the doubled step.  When the host refuses
//     both, the run gives EpochFull, the epoch names the error of the host, and this epoch and the next one go on.

#include <foundation/core/ChunkQueue.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/EpochArena.h>
#include <fixy/check/Check.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/EpochArena.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Columns.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;
using alloc::AllocError;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The requests of one door since the last plant, and the run of them that the host refuses.
struct PlantedRefusals final {
    std::uint64_t requests = 0;
    std::uint64_t first_refused = 0;
    std::uint64_t count = 0;

    // Refuses count requests from the one of that number, which starts at 1.
    void plant(std::uint64_t first, std::uint64_t refused) noexcept {
        *this = PlantedRefusals{.requests = 0, .first_refused = first, .count = refused};
    }
    void lift() noexcept { plant(0, 0); }

    [[nodiscard]] bool refuses_next() noexcept {
        ++requests;
        return requests - first_refused < count;
    }
};

// The program has one thread.
constinit PlantedRefusals heap_requests{};
constinit PlantedRefusals commit_requests{};
// True from a refused first request of a take to its second request.
constinit bool refuses_the_second_request = false;

// The first request of a take.  The answer holds for its second request too.
[[nodiscard]] bool refuses_this_take() noexcept {
    refuses_the_second_request = heap_requests.refuses_next();
    return refuses_the_second_request;
}

// The answer of a wrapper: the refusal, or what the door gives.
template <class Refusal, class Ask>
[[nodiscard]] auto answer(bool is_refused, Refusal refusal, Ask ask) noexcept -> decltype(ask()) {
    if (is_refused) return refusal;
    return ask();
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[linker-wrap-refused-takes]: the linker wrap of the doors to the heap and to the pages refuses the requests of a case")
extern "C" {
using HeapTake = ::foundation::core::Result<void*, ::foundation::alloc::AllocError>;
using Committed = ::foundation::core::Result<::foundation::os::CommittedRange, ::foundation::os::Errno>;

void* __real__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void* __real__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
    std::size_t bytes, std::size_t alignment, std::size_t written_now, ::foundation::core::Block block) noexcept;
HeapTake __real__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
Committed __real__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(
    ::foundation::os::Reservation& self, ::foundation::os::ReservedRange const& range) noexcept;

void* __wrap__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
void* __wrap__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
    std::size_t bytes, std::size_t alignment, std::size_t written_now, ::foundation::core::Block block) noexcept;
HeapTake __wrap__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept;
Committed __wrap__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(
    ::foundation::os::Reservation& self, ::foundation::os::ReservedRange const& range) noexcept;

void* __wrap__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return answer(refuses_this_take(), nullptr, [bytes, alignment] noexcept {
        return __real__ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
            bytes, alignment);
    });
}
void* __wrap__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
    std::size_t bytes, std::size_t alignment, std::size_t written_now, ::foundation::core::Block block) noexcept {
    return answer(refuses_this_take(), nullptr, [bytes, alignment, written_now, block] noexcept {
        return __real__ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE(
            bytes, alignment, written_now, block);
    });
}
HeapTake __wrap__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
    std::size_t bytes, std::size_t alignment) noexcept {
    return answer(
        refuses_the_second_request, ::fixy::err(::foundation::alloc::AllocError::out_of_memory),
        [bytes, alignment] noexcept {
            return __real__ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE(
                bytes, alignment);
        });
}
Committed __wrap__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(
    ::foundation::os::Reservation& self, ::foundation::os::ReservedRange const& range) noexcept {
    return answer(commit_requests.refuses_next(), ::fixy::err(::foundation::os::Errno::enomem),
                  [&self, &range] noexcept {
                      return __real__ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE(self, range);
                  });
}
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

[[nodiscard]] bool is_out_of_memory(AllocError error) noexcept { return error == AllocError::out_of_memory; }

std::uint64_t next_random(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t mixed = state;
    mixed = (mixed ^ (mixed >> 30)) * 0xBF58476D1CE4E5B9ULL;
    mixed = (mixed ^ (mixed >> 27)) * 0x94D049BB133111EBULL;
    return mixed ^ (mixed >> 31);
}

// An element that counts the calls of its constructor.
struct Counted final {
    static inline constinit std::uint64_t starts = 0;
    std::uint32_t value = 7;

    Counted() noexcept { ++starts; }
};

void test_a_refused_masked_array_starts_no_element() {
    core::MaskedCount const count = core::MaskedCount::check(64).expect("64 is a power of two");
    heap_requests.plant(1, 1);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::try_mint_masked_array<Counted>(kAlloc, count).is_err_and(is_out_of_memory));
    CRUCIBLE_TEST_ASSERT(kTest, Counted::starts == 0 && heap_requests.requests == 1);

    auto const array = ::fixy::try_mint_masked_array<Counted>(kAlloc, count).expect("the host has memory again");
    CRUCIBLE_TEST_ASSERT(kTest, Counted::starts == 64 && array.size() == 64);
    for (std::uint64_t key = 0; key < 128; ++key)
        CRUCIBLE_TEST_ASSERT(kTest, array.at_masked(key).value == 7);
    heap_requests.lift();
}

// The mint has three columns, so three requests.  A refusal of each one gives the error with no call.
void test_refused_columns_in_runs_call_nothing() {
    constexpr std::size_t kRun = 8;
    constexpr std::size_t kRows = 21;
    for (std::uint64_t refused = 1; refused <= 4; ++refused) {
        core::Atomic<std::size_t> inits{0};
        std::size_t ends = 0;
        auto const init = [&inits]<class Part>(Part part) noexcept {
            return [&inits, part](std::size_t position) noexcept {
                static_cast<void>(inits.fetch_add_acq_rel(1));
                return ::fixy::wrapping_narrow<Part>(position * 3 + part);
            };
        };
        heap_requests.plant(refused, 1);
        auto taken = ::fixy::try_mint_heap_columns_in_runs<kRun>(
            kAlloc, ::fixy::ElementCount{kRows}, [&ends](std::size_t /*end*/) noexcept { ++ends; },
            [&inits](std::size_t position) noexcept {
                static_cast<void>(inits.fetch_add_acq_rel(1));
                return std::uint64_t{position * 3 + 1};
            },
            init(std::uint32_t{2}), init(std::uint16_t{3}));
        if (refused <= 3) {
            CRUCIBLE_TEST_ASSERT(kTest, heap_requests.requests == refused);
            CRUCIBLE_TEST_ASSERT(kTest, taken.is_err_and(is_out_of_memory));
            CRUCIBLE_TEST_ASSERT(kTest, inits.load_acquire() == 0 && ends == 0);
            continue;
        }
        auto const columns = std::move(taken).expect("the host refuses no request of the last case");
        CRUCIBLE_TEST_ASSERT(kTest, columns.size() == kRows && ends == 3 && inits.load_acquire() == 3 * kRows);
        bool const is_each = ::fixy::with_rows(columns.view(), [](auto rows) noexcept {
            bool is_equal = true;
            std::uint64_t position = 0;
            for (auto const row : rows.rows()) {
                is_equal = is_equal && rows.at(::fixy::index<0>(), row) == position * 3 + 1
                        && rows.at(::fixy::index<1>(), row) == position * 3 + 2
                        && rows.at(::fixy::index<2>(), row) == position * 3 + 3;
                ++position;
            }
            return is_equal;
        });
        CRUCIBLE_TEST_ASSERT(kTest, is_each);
    }
    heap_requests.lift();
}

constexpr std::uint64_t kChunkRows = 8;
using Queue = ::fixy::ChunkQueue<kChunkRows, std::uint64_t, std::uint32_t>;

// The value of each column of a row of the cases, from its position and the round.
[[nodiscard]] std::uint64_t wide_of(std::uint64_t round, std::uint64_t position) noexcept {
    return round << 32 | position;
}
[[nodiscard]] std::uint32_t narrow_of(std::uint64_t position) noexcept {
    return ::fixy::wrapping_narrow<std::uint32_t>(position * 5 + 1);
}

void expect_rows(Queue const& queue, std::uint64_t round, std::uint64_t first, std::uint64_t end) {
    CRUCIBLE_TEST_ASSERT(kTest, queue.first() == first && queue.end() == end);
    for (std::uint64_t position = first; position != end; ++position)
        CRUCIBLE_TEST_ASSERT(kTest, queue.read<0>(position) == wide_of(round, position)
                                        && queue.read<1>(position) == narrow_of(position));
}

// Each round appends, drops and cuts, and the host refuses about one request of three.
void test_a_queue_keeps_its_rows_at_each_refusal() {
    std::uint64_t state = 0x5EED;
    std::uint64_t refused_appends = 0;
    std::uint64_t refused_cuts = 0;
    for (std::uint64_t round = 0; round < 60; ++round) {
        Queue queue{};
        std::uint64_t first = 0;
        std::uint64_t end = 0;
        for (std::uint64_t step = 0; step < 300; ++step) {
            bool const is_refused = next_random(state) % 3 == 0;
            heap_requests.plant(is_refused ? 1 + next_random(state) % 2 : 0, is_refused ? 1 : 0);
            std::uint64_t const choice = next_random(state) % 16;
            if (choice == 0) {
                first += next_random(state) % (end - first + 1);
                queue.drop_before(first);
            } else if (choice == 1) {
                std::uint64_t const position = first + next_random(state) % (end - first + 1);
                auto blocks = queue.try_take_front_blocks(kAlloc, position);
                expect_rows(queue, round, first, end);
                if (blocks.is_err()) {
                    ++refused_cuts;
                    CRUCIBLE_TEST_ASSERT(kTest, is_refused && blocks.is_err_and(is_out_of_memory));
                    continue;
                }
                std::uint64_t const requests = heap_requests.requests;
                auto cut = std::move(blocks).expect("the test above found the blocks");
                CRUCIBLE_TEST_ASSERT(kTest, cut.position() == position);
                Queue const front = std::move(cut).cut();
                CRUCIBLE_TEST_ASSERT(kTest, heap_requests.requests == requests);
                // The front of no row is the empty queue, which starts at 0.
                if (position == first) {
                    expect_rows(front, round, 0, 0);
                } else {
                    expect_rows(front, round, first, position);
                }
                first = position;
            } else {
                bool const is_put = queue.try_append(kAlloc, wide_of(round, end), narrow_of(end)).is_ok();
                CRUCIBLE_TEST_ASSERT(kTest, is_put || (is_refused && end % kChunkRows == 0));
                refused_appends += is_put ? 0 : 1;
                end += is_put ? 1 : 0;
            }
            CRUCIBLE_TEST_ASSERT(kTest, queue.first() == first && queue.end() == end);
        }
        expect_rows(queue, round, first, end);
    }
    heap_requests.lift();
    CRUCIBLE_TEST_ASSERT(kTest, refused_appends > 200 && refused_cuts > 100);
}

void test_a_refused_chunk_appends_no_row() {
    Queue queue{};
    // The first chunk takes the directory and then the chunk.
    for (std::uint64_t refused = 1; refused <= 2; ++refused) {
        heap_requests.plant(refused, 1);
        CRUCIBLE_TEST_ASSERT(kTest, queue.try_append_chunk(kAlloc).is_err_and(is_out_of_memory));
        CRUCIBLE_TEST_ASSERT(kTest, queue.size() == 0 && queue.chunk_count() == 0);
    }
    heap_requests.lift();
    CRUCIBLE_TEST_ASSERT(kTest, queue.try_append_chunk(kAlloc).is_ok() && queue.end() == kChunkRows);
    CRUCIBLE_TEST_ASSERT(kTest, queue.read<0>(kChunkRows - 1) == 0 && queue.chunk_count() == 1);
}

// The family of the arena of the case.
struct[[= ::foundation::brand::arena_family_brand{}]] RefusedArena final {};

void test_a_first_block_comes_before_the_objects() {
    constexpr std::size_t kBytes = 4096;
    auto arena = core::mint_bump_arena<RefusedArena>(core::ByteCount{std::size_t{4096}});
    heap_requests.plant(1, 1);
    CRUCIBLE_TEST_ASSERT(kTest, arena.try_take_block(kAlloc).is_err_and(is_out_of_memory));
    CRUCIBLE_TEST_ASSERT(kTest, arena.retained_bytes() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, arena.try_take_block(kAlloc).is_ok() && arena.retained_bytes() == kBytes);
    // A second call takes no block.
    CRUCIBLE_TEST_ASSERT(kTest, arena.try_take_block(kAlloc).is_ok() && arena.retained_bytes() == kBytes);
    CRUCIBLE_TEST_ASSERT(kTest, heap_requests.requests == 2);
    // The block holds each of its bytes, and no take asks the heap.
    auto const run = arena.array(kAlloc, kBytes / sizeof(std::uint64_t), std::uint64_t{9});
    for (std::uint64_t const word : run.view())
        CRUCIBLE_TEST_ASSERT(kTest, word == 9);
    CRUCIBLE_TEST_ASSERT(kTest, arena.retained_bytes() == kBytes && heap_requests.requests == 2);

    // The bytes that an alignment skips count too.  These objects have 4,090 bytes in all, and the last one begins
    // behind a gap of 7 bytes.  So it does not fit, and it takes a second block.
    auto gapped = core::mint_bump_arena<RefusedArena>(core::ByteCount{std::size_t{4096}});
    CRUCIBLE_TEST_ASSERT(kTest, gapped.try_take_block(kAlloc).is_ok());
    static_cast<void>(gapped.array(kAlloc, 1, std::uint8_t{1}));
    static_cast<void>(gapped.array(kAlloc, 510, std::uint64_t{2}));
    static_cast<void>(gapped.array(kAlloc, 1, std::uint8_t{3}));
    CRUCIBLE_TEST_ASSERT(kTest, gapped.retained_bytes() == kBytes && heap_requests.requests == 3);
    static_cast<void>(gapped.array(kAlloc, 1, std::uint64_t{4}));
    CRUCIBLE_TEST_ASSERT(kTest, gapped.retained_bytes() > kBytes);
    heap_requests.lift();
}

// The take for a thread that fills the block now gives a refusal back in the same way.
template <std::size_t Size>
void test_a_first_block_for_a_fill_now_can_be_refused() {
    constexpr ::foundation::effects::Block kBlock = ::foundation::effects::testing::test().block;
    constexpr core::ByteCount kFilledNow{Size / 2};
    auto arena = core::mint_bump_arena<RefusedArena>(core::ByteCount{Size});
    heap_requests.plant(1, 1);
    CRUCIBLE_TEST_ASSERT(kTest, arena.try_take_block(kAlloc, kBlock, kFilledNow).is_err_and(is_out_of_memory));
    CRUCIBLE_TEST_ASSERT(kTest, arena.retained_bytes() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, arena.try_take_block(kAlloc, kBlock, kFilledNow).is_ok());
    // A second call of each form takes no block.
    CRUCIBLE_TEST_ASSERT(kTest, arena.try_take_block(kAlloc, kBlock, kFilledNow).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, arena.try_take_block(kAlloc).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, arena.retained_bytes() == Size && heap_requests.requests == 2);
    heap_requests.lift();
}

// The owner of an epoch arena of 64 MiB.
struct RefusedScratch {
    struct[[= ::foundation::brand::arena_member_brand{}]] Arena final {
        static consteval core::ByteCount epoch_budget() noexcept { return core::ByteCount{std::size_t{64} << 20}; }
    };
    ::fixy::EpochArena<Arena> arena = ::fixy::mint_epoch_arena<Arena>(core::ByteCount{std::size_t{64} << 10});
};

void test_a_refused_commit_gives_the_run_back() {
    using Epoch = alloc::Epoch<::fixy::EpochOf<RefusedScratch::Arena>>;
    constexpr std::size_t kFirst = std::size_t{64} << 10;
    RefusedScratch scratch{};
    CRUCIBLE_TEST_ASSERT(kTest, scratch.arena.committed_bytes() >= kFirst);
    std::size_t const committed = scratch.arena.committed_bytes();

    // The host refuses the doubled step and gives the bytes of the run.
    commit_requests.plant(1, 1);
    scratch.arena.with_epoch([committed](Epoch& epoch) noexcept {
        auto const run = epoch.array(kAlloc, committed + 1, std::byte{5});
        CRUCIBLE_TEST_ASSERT(kTest, run.is_ok());
    });
    CRUCIBLE_TEST_ASSERT(kTest, commit_requests.requests == 2);
    std::size_t const grown = scratch.arena.committed_bytes();
    CRUCIBLE_TEST_ASSERT(kTest, grown > committed && grown < 2 * committed);

    // The host refuses both requests, two times.  The epoch goes on with the bytes that it has.
    commit_requests.plant(1, 4);
    scratch.arena.with_epoch([grown](Epoch& epoch) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, epoch.array(kAlloc, std::size_t{16}, std::byte{6}).is_ok());
        for (std::uint32_t turn = 0; turn < 2; ++turn) {
            auto const refused = epoch.array(kAlloc, grown, std::byte{7});
            CRUCIBLE_TEST_ASSERT(kTest, refused.is_err_and([grown](::fixy::EpochFull full) noexcept {
                return full.spend.raw() == grown && full.spent.raw() == 16;
            }));
            CRUCIBLE_TEST_ASSERT(kTest, epoch.commit_refusal().is_some_and(
                                            [](os::Errno error) noexcept { return error == os::Errno::enomem; }));
        }
        CRUCIBLE_TEST_ASSERT(kTest, epoch.array(kAlloc, std::size_t{16}, std::byte{8}).is_ok());
        // A run past the budget asks the host for nothing, and the host names no error for it.
        auto const past_the_budget = epoch.array(kAlloc, std::size_t{65} << 20, std::byte{9});
        CRUCIBLE_TEST_ASSERT(
            kTest, past_the_budget.is_err_and([](::fixy::EpochFull full) noexcept { return full.spent.raw() == 32; }));
        CRUCIBLE_TEST_ASSERT(kTest, epoch.commit_refusal().is_none());
    });
    CRUCIBLE_TEST_ASSERT(kTest, commit_requests.requests == 4 && scratch.arena.committed_bytes() == grown);

    // The next epoch gets the run that the host refused.
    commit_requests.lift();
    scratch.arena.with_epoch([grown](Epoch& epoch) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, epoch.commit_refusal().is_none());
        CRUCIBLE_TEST_ASSERT(kTest, epoch.array(kAlloc, 2 * grown, std::byte{7}).is_ok());
    });
}

}  // namespace

int main() {
    test_a_refused_masked_array_starts_no_element();
    test_refused_columns_in_runs_call_nothing();
    test_a_queue_keeps_its_rows_at_each_refusal();
    test_a_refused_chunk_appends_no_row();
    test_a_first_block_comes_before_the_objects();
    test_a_first_block_for_a_fill_now_can_be_refused<4096>();
    test_a_first_block_for_a_fill_now_can_be_refused<std::size_t{5} << 20>();
    test_a_refused_commit_gives_the_run_back();
    ::fixy::check::pass(kTest, "test_core_refused_takes: passed\n");
    return 0;
}
