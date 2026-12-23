// The chunk source of a window (the chunk source of foundation/alloc/Window.h),
// with eight threads that claim and commit chunks at the same time.
//
//   - Eight threads claim each chunk of a window of 4 GiB that is not a
//     guard, and each one starts it: the claim commits the extent and the
//     records of the chunk, and the start builds its record and writes its
//     entry.  The claims sum to the count of the chunks that are not guards,
//     so no chunk has two claims and no chunk stays free.
//   - The entry of each chunk names one of the eight threads, and the record
//     of the chunk names the same owner, with the state owned.
//   - The word of each extent reads committed, so no commit of an extent
//     lost its claim.  The losers of each claim wait for the winner.
//   - A guard chunk has no owner, and a claim after the last chunk gives the
//     refusal of a full window.
//   - One thread claims the chunks of a second window in the order of their
//     index, with the guard of each extent skipped.
//   - A window that moved has the empty record under its old name.  A second
//     source that takes the old name claims no chunk and has the empty views.
//     Only the source writes the map, so the old name writes no entry (the
//     check file of foundation/alloc/Window.h).
//   - The owner heap gives its chunk to another heap: the record and the
//     entry name the new heap, and the owner check of the old heap gives
//     none.
//   - The OwnedChunk of a start and the one of the owner check of the map
//     name the same chunk, and the owner check of another heap gives none.
//     The check file of foundation/alloc/ChunkMap.h holds that the owner
//     check takes no entry that names no heap, and that a start takes only
//     the linear claim of a chunk, so no chunk has a second start.
//   - A start of a chunk builds no record of a unit, and a start of a slab
//     builds the record of its unit alone and marks it built, so the voucher
//     gives the Built of that unit and none for another.  A second start of
//     one slab ends the process.
//
// The test runs in the default and the tsan presets, with no suppression.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/alloc/Window.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Immortal.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr std::size_t kWindowBytes = std::size_t{4} << 30;
// The chunks of a window of 4 GiB that are not guards: 4 extents of 511.
constexpr std::uint32_t kOwnableChunks = 4 * (alloc::kChunksPerExtent - 1);

[[nodiscard]] alloc::Window reserve_test_window() noexcept {
    alloc::WindowDiagnostic diagnostic{};
    return alloc::reserve_window(os::ReserveCap{kWindowBytes}, core::to(diagnostic))
        .expect("the ladder gives a window of 4 GiB under the cap");
}

// The counts of the claims of the eight threads.
constinit core::Atomic<std::uint32_t> shared_claims{0};
constinit core::Atomic<std::uint32_t> shared_refusals{0};

// True for the refusal of a window whose each chunk has a claim.
[[nodiscard]] bool is_window_full(alloc::TakeRefusal refusal) noexcept {
    return refusal.part == alloc::TakePart::window_full;
}

// True when the source refuses a claim, because each chunk has one.  A claim
// that it gives goes to its start, so no path of the test ends a claim with no
// start.
[[nodiscard]] bool is_claim_refused(alloc::ChunkSource& source) noexcept {
    return source.claim_chunk().match(
        [&source](alloc::ClaimedChunk claim) noexcept {
            static_cast<void>(source.start_chunk(std::move(claim), alloc::owner_entry_of(alloc::HeapId{1})));
            return false;
        },
        [](alloc::TakeRefusal refusal) noexcept { return is_window_full(refusal); });
}

// The work of one thread: claim chunks until the window has none, and give
// each one the owner of the thread.  The count of the claims goes into the
// shared count.  A claim with no committed extent, and an end of the claims by
// another refusal than the full window, go into the count of refusals.  The
// chunk source lives in an Immortal of the test, as the source of the host
// window lives in an Immortal of the root of the allocator, and each thread
// takes a Ref of it, with the brand of the fill of the test.  The window stays
// mapped to the end of the process.
template <::foundation::brand::IsBrand Brand>
struct Claimer {
    alloc::HeapId heap;
    core::Ref<alloc::ChunkSource, Brand> shared_source;

    // Claims one chunk and starts it.  False when the source refuses.
    [[nodiscard]] bool take_one() const noexcept {
        alloc::ChunkSource& source = *shared_source;
        return source.claim_chunk().match(
            [&source, owner = alloc::owner_entry_of(heap)](alloc::ClaimedChunk claim) noexcept {
                if (!source.is_extent_committed(claim.chunk())) static_cast<void>(shared_refusals.fetch_add_acq_rel(1));
                static_cast<void>(source.start_chunk(std::move(claim), owner));
                return true;
            },
            [](alloc::TakeRefusal refusal) noexcept {
                if (!is_window_full(refusal)) static_cast<void>(shared_refusals.fetch_add_acq_rel(1));
                return false;
            });
    }

    void operator()() const noexcept {
        std::uint32_t taken = 0;
        while (take_one())
            ++taken;
        static_cast<void>(shared_claims.fetch_add_acq_rel(taken));
    }
};

void eight_threads_claim_each_chunk_once(TestRunnerCtx const& test) {
    core::Immortal<alloc::ChunkSource> held_source{};
    auto const shared_source = held_source.fill(reserve_test_window());
    Claimer one{alloc::HeapId{1}, shared_source};
    Claimer two{alloc::HeapId{2}, shared_source};
    Claimer three{alloc::HeapId{3}, shared_source};
    Claimer four{alloc::HeapId{4}, shared_source};
    Claimer five{alloc::HeapId{5}, shared_source};
    Claimer six{alloc::HeapId{6}, shared_source};
    Claimer seven{alloc::HeapId{7}, shared_source};
    Claimer eight{alloc::HeapId{8}, shared_source};
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, test, "the eight threads claim chunks of one source on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(one), std::move(two),
                                         std::move(three), std::move(four), std::move(five), std::move(six),
                                         std::move(seven), std::move(eight))
        .expect("the host starts the eight threads of the test");
    CRUCIBLE_TEST_ASSERT(test, shared_refusals.load_acquire() == 0);
    CRUCIBLE_TEST_ASSERT(test, shared_claims.load_acquire() == kOwnableChunks);
    alloc::ChunkSource& source = *shared_source;
    alloc::WindowRecord const record = source.record();
    std::uint32_t owned = 0;
    bool is_each_guard_free = true;
    bool is_each_record_owned = true;
    for (std::uint32_t index = 0; index < record.chunk_count(); ++index) {
        alloc::ChunkIndex const chunk{index};
        alloc::AddressWord const first_byte = record.address_of(chunk);
        alloc::ChunkOwner const entry = record.chunk_map().owner_of(first_byte);
        if (alloc::is_guard_chunk(chunk)) {
            is_each_guard_free = is_each_guard_free && entry == alloc::ChunkOwner::none;
            continue;
        }
        bool const is_thread_entry = entry != alloc::ChunkOwner::none && static_cast<std::uint16_t>(entry) <= 8;
        if (is_thread_entry) ++owned;
        core::Option<alloc::OwnedChunk> checked =
            alloc::OwnedChunk::check(record.chunk_map(), first_byte, record.base(),
                                     alloc::heap_of(entry).value_or(alloc::HeapId{alloc::kLastHeapId}));
        if (checked.is_none()) {
            is_each_record_owned = false;
            continue;
        }
        alloc::OwnedChunk const mine = std::move(checked).expect("the test above found the chunk");
        auto const meta = source.chunk_view().at(alloc::ChunkVoucher::chunk_of(mine));
        is_each_record_owned = is_each_record_owned && mine.chunk() == chunk && meta->owner() == entry
                            && meta->state().is_in<alloc::ChunkOwned>()
                            && meta->live_generation() == alloc::LiveGeneration{0U};
        CRUCIBLE_TEST_ASSERT(test, source.is_extent_committed(chunk));
    }
    CRUCIBLE_TEST_ASSERT(test, owned == kOwnableChunks);
    CRUCIBLE_TEST_ASSERT(test, is_each_record_owned);
    CRUCIBLE_TEST_ASSERT(test, is_each_guard_free);
    CRUCIBLE_TEST_ASSERT(test, is_claim_refused(source));
    pass(test, "  eight_threads_claim_each_chunk_once: PASSED\n");
}

void one_thread_claims_in_order(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    std::uint32_t expected = 0;
    std::uint32_t claims = 0;
    bool is_in_order = true;
    // Claims one chunk and compares it with the next index that is no guard.
    // Each claim goes to its start, which builds the record of the chunk in the
    // metadata region.
    auto const take_one = [&source, &expected, &claims, &is_in_order]() noexcept -> bool {
        return source.claim_chunk().match(
            [&source, &expected, &claims, &is_in_order](alloc::ClaimedChunk claim) noexcept {
                if (alloc::is_guard_chunk(alloc::ChunkIndex{expected})) ++expected;
                is_in_order = is_in_order && claim.chunk() == alloc::ChunkIndex{expected};
                static_cast<void>(source.start_chunk(std::move(claim), alloc::owner_entry_of(alloc::HeapId{1})));
                ++expected;
                ++claims;
                return true;
            },
            [](alloc::TakeRefusal) noexcept { return false; });
    };
    while (take_one()) {}
    CRUCIBLE_TEST_ASSERT(test, is_in_order);
    CRUCIBLE_TEST_ASSERT(test, claims == kOwnableChunks);
    CRUCIBLE_TEST_ASSERT(test, is_claim_refused(source));
    pass(test, "  one_thread_claims_in_order: PASSED\n");
}

// Each function below takes one window through two parameters, so the rule
// use-after-move does not see that the old name moved.

void claim_under_two_names(TestRunnerCtx const& test, alloc::Window& window, alloc::Window& old_name) {
    alloc::ChunkSource first{std::move(window)};
    alloc::ChunkSource second{std::move(old_name)};
    alloc::ClaimedChunk claim = first.claim_chunk().expect("the window that moved in holds a chunk");
    static_cast<void>(first.start_chunk(std::move(claim), alloc::owner_entry_of(alloc::HeapId{1})));
    CRUCIBLE_TEST_ASSERT(test, is_claim_refused(second));
    CRUCIBLE_TEST_ASSERT(test, second.record().is_empty());
    CRUCIBLE_TEST_ASSERT(test, second.chunk_view().is_empty() && second.slab_view().is_empty());
    CRUCIBLE_TEST_ASSERT(test, !first.chunk_view().is_empty() && !first.slab_view().is_empty());
}

void old_name_of_a_window_names_no_chunk(TestRunnerCtx const& test) {
    alloc::Window window = reserve_test_window();
    claim_under_two_names(test, window, window);
    pass(test, "  old_name_of_a_window_names_no_chunk: PASSED\n");
}

// The owner heap gives its chunk to another heap: the record and the entry
// name the new heap, so the owner check of the new heap gives the chunk, and
// the owner check of the old heap gives none.  The life of the old heap
// ends, so the record stays owned at the next generation, and a proof of the
// old life reads as ended.  The entry of the next chunk stays empty.
void owner_gives_its_chunk_to_another_heap(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::HeapId const old_heap{3};
    alloc::HeapId const new_heap{9};
    alloc::ClaimedChunk claim = source.claim_chunk().expect("a new window holds a chunk");
    alloc::ChunkIndex const chunk = claim.chunk();
    alloc::OwnedChunk const started = source.start_chunk(std::move(claim), alloc::owner_entry_of(old_heap));
    alloc::ChunkBuilt const chunk_built = alloc::ChunkVoucher::chunk_of(started);
    alloc::CheckedBuilt<alloc::ChunkMeta, alloc::ChunkRecordTag> const old_life =
        source.chunk_view().checked(chunk_built);
    source.set_owner(started, alloc::owner_entry_of(new_heap));
    auto const meta = source.chunk_view().at(chunk_built);
    CRUCIBLE_TEST_ASSERT(test, meta->state().is_in<alloc::ChunkOwned>()
                                   && meta->live_generation() == alloc::LiveGeneration{1U});
    CRUCIBLE_TEST_ASSERT(test, source.chunk_view().check(old_life).is_none());
    alloc::WindowRecord const record = source.record();
    alloc::AddressWord const inside{static_cast<std::uint64_t>(record.address_of(chunk)) + 4096};
    CRUCIBLE_TEST_ASSERT(test, record.chunk_map().owner_of(inside) == alloc::owner_entry_of(new_heap));
    CRUCIBLE_TEST_ASSERT(test, source.chunk_view().at(alloc::ChunkVoucher::chunk_of(started))->owner()
                                   == alloc::owner_entry_of(new_heap));
    alloc::BiasedChunkMap const map = record.chunk_map();
    CRUCIBLE_TEST_ASSERT(test, alloc::OwnedChunk::check(map, inside, record.base(), new_heap).is_some());
    CRUCIBLE_TEST_ASSERT(test, alloc::OwnedChunk::check(map, inside, record.base(), old_heap).is_none());
    alloc::ChunkIndex const next{chunk.raw() + 1};
    CRUCIBLE_TEST_ASSERT(test, record.chunk_map().owner_of(record.address_of(next)) == alloc::ChunkOwner::none);
    pass(test, "  owner_gives_its_chunk_to_another_heap: PASSED\n");
}

// The text of the fatal invariant that a second start of one slab breaks.
constexpr ::fixy::TextView kSlabStartedTwice{
    "fatal invariant failed: ((static_cast<std::uint32_t>(meta->built_units()) >> unit.raw()) & 1U) == 0"};

void chunk_starts_one_time(TestRunnerCtx const& test) {
    alloc::ChunkSource source{reserve_test_window()};
    alloc::HeapId const heap{3};
    alloc::HeapId const other{4};
    alloc::ClaimedChunk claim = source.claim_chunk().expect("a new window holds a chunk");
    alloc::ChunkIndex const chunk = claim.chunk();
    alloc::OwnedChunk const started = source.start_chunk(std::move(claim), alloc::owner_entry_of(heap));
    alloc::WindowRecord const record = source.record();
    alloc::AddressWord const inside{static_cast<std::uint64_t>(record.address_of(chunk)) + 4096};
    alloc::BiasedChunkMap const map = record.chunk_map();
    alloc::OwnedChunk const checked =
        alloc::OwnedChunk::check(map, inside, record.base(), heap).expect("the entry names the heap");
    CRUCIBLE_TEST_ASSERT(test, started.chunk() == chunk && checked.chunk() == chunk);
    CRUCIBLE_TEST_ASSERT(test, alloc::OwnedChunk::check(map, inside, record.base(), other).is_none());
    // A start of a chunk builds no record of a unit.  A start of a slab
    // builds the record of its unit alone, in zero bytes.
    alloc::ChunkView const chunks = source.chunk_view();
    alloc::ChunkBuilt const chunk_built = alloc::ChunkVoucher::chunk_of(started);
    alloc::UnitIndex const third{core::StaticIndex<3>{}};
    alloc::UnitIndex const fourth{core::StaticIndex<4>{}};
    CRUCIBLE_TEST_ASSERT(test, chunks.at(chunk_built)->built_units() == alloc::BuiltUnits{});
    alloc::SlabBuilt const slab = source.start_slab(started, third);
    CRUCIBLE_TEST_ASSERT(test, chunks.at(chunk_built)->built_units() == alloc::BuiltUnits{std::uint32_t{1} << 3});
    CRUCIBLE_TEST_ASSERT(test, alloc::ChunkVoucher::slab_of(chunks, chunk_built, third).is_some());
    CRUCIBLE_TEST_ASSERT(test, alloc::ChunkVoucher::slab_of(chunks, chunk_built, fourth).is_none());
    CRUCIBLE_TEST_ASSERT(test, alloc::ChunkVoucher::chunk_of(slab) == chunk_built);
    auto const meta = source.slab_view().at(slab);
    CRUCIBLE_TEST_ASSERT(test,
                         meta->size_class().is_none() && meta->free_count().raw() == 0 && meta->heap_child().is_none());
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            alloc::ChunkSource twice{reserve_test_window()};
            alloc::ClaimedChunk first = twice.claim_chunk().expect("a new window holds a chunk");
            alloc::OwnedChunk const owned =
                twice.start_chunk(std::move(first), alloc::owner_entry_of(alloc::HeapId{6}));
            alloc::UnitIndex const unit{core::StaticIndex<0>{}};
            static_cast<void>(twice.start_slab(owned, unit));
            static_cast<void>(twice.start_slab(owned, unit));
        },
        kSlabStartedTwice);
    pass(test, "  chunk_starts_one_time: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    eight_threads_claim_each_chunk_once(test);
    one_thread_claims_in_order(test);
    old_name_of_a_window_names_no_chunk(test);
    owner_gives_its_chunk_to_another_heap(test);
    chunk_starts_one_time(test);
    pass(test, "test_alloc_chunk_source: PASSED\n");
    return 0;
}
