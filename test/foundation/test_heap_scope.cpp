// The typed testing door of foundation/heap/HeapScope.h.
//
//   - A scope of a new thread claims the heap of the thread, and its blocks
//     of the classes 1, 8, 32, 33 and 52 lie in chunks of that heap.
//   - The census of the scope counts each block that the body holds, and
//     after the release of each block and a flush of the bins, no slot of the
//     heap is taken.
//   - Two scopes of the thread, one after the other, name the same heap.
//   - A local release sets no erased mark, an erased release sets it, and the
//     refill of the empty bin and a flush of the bins clear it.
//   - In a child process, a bad word of the erased release among local blocks
//     survives the flush that keeps it, and the next flush ends the process.
//   - In a child process of a build with AddressSanitizer, a local box that a region
//     ends by hand gives a report at its second release.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/heap/HeapScope.h>
#include <foundation/heap/RawHeap.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace heap = ::foundation::heap;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// The raw doors of the engine for the test (foundation/heap/RawHeap.h).
[[nodiscard]] alloc::AddressWord allocate_raw(alloc::HeapState& state, alloc::SizeClass size_class) noexcept {
    return heap::RawHeap::allocate(::foundation::effects::testing::test(), state, size_class);
}
void release_raw(alloc::HeapState& state, alloc::SizeClass size_class, alloc::AddressWord block) noexcept {
    heap::RawHeap::release(::foundation::effects::testing::test(), state, size_class, block);
}

// The value of body, which runs on a second thread that the call joins.
template <class Body>
[[nodiscard]] auto on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                            .expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

// True when the heap of the calling thread owns the chunk of the block.
[[nodiscard]] bool is_own_block(alloc::AddressWord block) noexcept {
    alloc::HeapState const& current = alloc::current_heap();
    return current.chunk_map().owner_of(block) == current.self();
}

void scope_gives_and_takes_blocks(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        bool const was_sentinel = alloc::is_sentinel(alloc::current_heap());
        return heap::mint_heap_scope(
            ::foundation::effects::testing::test().alloc, [was_sentinel](auto& scope) noexcept {
                auto first = scope.template allocate<alloc::SizeClass::constant<1>()>();
                auto eighth = scope.template allocate<alloc::SizeClass::constant<8>()>();
                auto small_last = scope.template allocate<alloc::SizeClass::constant<32>()>();
                auto medium_first = scope.template allocate<alloc::SizeClass::constant<33>()>();
                auto medium_last = scope.template allocate<alloc::SizeClass::constant<52>()>();
                bool const are_own = is_own_block(first.address()) && is_own_block(eighth.address())
                                  && is_own_block(small_last.address()) && is_own_block(medium_first.address())
                                  && is_own_block(medium_last.address());
                alloc::HeapCensus const held = scope.census();
                bool const counts_held = held.taken_slots().raw() == 5 + held.binned_blocks().raw();
                scope.release(std::move(first));
                scope.release(std::move(eighth));
                scope.release(std::move(small_last));
                scope.release(std::move(medium_first));
                scope.release(std::move(medium_last));
                scope.flush_bins();
                alloc::HeapCensus const after = scope.census();
                bool const is_empty = after.taken_slots().raw() == 0 && after.chunks_with_taken_slots().raw() == 0
                                   && after.empty_slabs().raw() == after.slabs().raw();
                return was_sentinel && !alloc::is_sentinel(alloc::current_heap()) && are_own && counts_held && is_empty;
            });
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  scope_gives_and_takes_blocks: PASSED\n");
}

void two_scopes_name_one_heap(TestRunnerCtx const& test) {
    std::uint16_t const first_entry =
        heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept {
            auto block = scope.template allocate<alloc::SizeClass::constant<4>()>();
            auto const entry = static_cast<std::uint16_t>(alloc::current_heap().chunk_map().owner_of(block.address()));
            scope.release(std::move(block));
            return entry;
        });
    std::uint16_t const second_entry =
        heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept {
            auto block = scope.template allocate<alloc::SizeClass::constant<4>()>();
            auto const entry = static_cast<std::uint16_t>(alloc::current_heap().chunk_map().owner_of(block.address()));
            scope.release(std::move(block));
            return entry;
        });
    CRUCIBLE_TEST_ASSERT(test, first_entry != 0 && first_entry == second_entry);
    CRUCIBLE_TEST_ASSERT(test, first_entry == static_cast<std::uint16_t>(alloc::current_heap().self()));
    pass(test, "  two_scopes_name_one_heap: PASSED\n");
}

// The text of the fatal invariant that an emptied block breaks at the release.
constexpr ::fixy::TextView kEmptiedBlock{"fatal invariant failed: held.address_ != ::foundation::alloc::AddressWord{}"};

// Two parameters name one block, so the rule use-after-move does not see that
// the old name moved.  Each function below ends the process: at the release of
// the old name, and else at its own end.  The kind two-names of the rule
// view-escape refuses each call that gives one block to two parameters, so
// each such call of a test stands in a PROBE region.
//
// The block is released under the first name, and then under the old name.
// With a block that a release leaves full, the bin gives one block to two
// owners.
template <class Scope, class Block>
[[noreturn]] void release_twice(Scope& scope, Block& block, Block& old_name) noexcept {
    scope.release(std::move(block));
    scope.release(std::move(old_name));
    ::fixy::fatal("the block was released two times");
}

// The block moves out under the first name, and the release of the old name
// follows.
template <class Scope, class Block>
[[noreturn]] void release_the_old_name(Scope& scope, Block& block, Block& old_name) noexcept {
    Block moved{std::move(block)};
    scope.release(std::move(old_name));
    scope.release(std::move(moved));
    ::fixy::fatal("the old name of a moved block was released");
}

// The block moves out under the first name by an assignment over an empty name,
// and the release of the old name follows.
template <class Scope, class Block>
[[noreturn]] void release_the_old_name_after_an_assignment(Scope& scope, Block& block, Block& old_name,
                                                           Block& target) noexcept {
    scope.release(std::move(target));
    target = std::move(block);
    scope.release(std::move(old_name));
    scope.release(std::move(target));
    ::fixy::fatal("the old name of an assigned block was released");
}

// A move and a release empty a block, so the release of the old name ends the
// process.  Each violation runs in a child process, which ends by the abort of
// the fatal invariant.
void old_name_of_a_block_ends_the_process(TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            static_cast<void>(
                heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept -> int {
                    auto block = scope.template allocate<alloc::SizeClass::constant<4>()>();
                    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[parameters-get-block]: two parameters get one block, so a release ends the process")
                    release_twice(scope, block, block);
                    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
                }));
        },
        kEmptiedBlock);
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            static_cast<void>(
                heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept -> int {
                    auto block = scope.template allocate<alloc::SizeClass::constant<4>()>();
                    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[old-name-block-ends-process]: two parameters get one block, so a release ends the process")
                    release_the_old_name(scope, block, block);
                    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
                }));
        },
        kEmptiedBlock);
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            static_cast<
                void>(heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept -> int {
                auto block = scope.template allocate<alloc::SizeClass::constant<4>()>();
                auto target = scope.template allocate<alloc::SizeClass::constant<4>()>();
                CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[heap-scope-parameters-get-block]: two parameters get one block, so a release ends the process")
                release_the_old_name_after_an_assignment(scope, block, block, target);
                CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
            }));
        },
        kEmptiedBlock);
    pass(test, "  old_name_of_a_block_ends_the_process: PASSED\n");
}

// The raw release of the testing door takes each raw word, also the address
// 0, and only a flush checks it.  So in a test a scope can give a block at the
// address 0.  The optimizer has no fact about a word of a bin, so the release
// of that block ends the process in each build.
void block_at_address_zero_ends_the_process(TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            static_cast<void>(
                heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept {
                    release_raw(alloc::current_heap(), alloc::SizeClass::constant<4>(), alloc::AddressWord{});
                    auto block = scope.template allocate<alloc::SizeClass::constant<4>()>();
                    scope.release(std::move(block));
                    return 0;
                }));
        },
        kEmptiedBlock);
    pass(test, "  block_at_address_zero_ends_the_process: PASSED\n");
}

// A block that moved releases as the block that it came from, and two blocks
// that a scope holds at one time have two addresses.
void moved_block_releases(TestRunnerCtx const& test) {
    bool const is_sound = heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept {
        auto first = scope.template allocate<alloc::SizeClass::constant<4>()>();
        auto second = scope.template allocate<alloc::SizeClass::constant<4>()>();
        bool const are_apart = first.address() != second.address();
        alloc::AddressWord const address = first.address();
        auto moved = std::move(first);
        bool const is_kept = moved.address() == address;
        scope.release(std::move(moved));
        auto again = scope.template allocate<alloc::SizeClass::constant<4>()>();
        bool const is_reused = again.address() == address;
        scope.release(std::move(again));
        scope.release(std::move(second));
        return are_apart && is_kept && is_reused;
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  moved_block_releases: PASSED\n");
}

// The raw words that a test holds at one time: more than one bin of the
// class 4 and one block.
constexpr std::size_t kMostWords = 256;

// The erased mark of a bin (the erased mark of foundation/alloc/HeapFront.h):
// a local release sets no mark, an erased release sets it, the refill of the
// empty bin clears it, and a flush of the bins clears it.
void erased_mark_follows_the_releases(TestRunnerCtx const& test) {
    bool const is_sound = on_other_thread([] noexcept {
        return heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept {
            constexpr alloc::SizeClass kClass = alloc::SizeClass::constant<4>();
            alloc::HeapState& state = alloc::current_heap();
            auto block = scope.template allocate<kClass>();
            scope.release(std::move(block));
            bool const local_sets_none = scope.census().erased_bins().raw() == 0;
            release_raw(state, kClass, allocate_raw(state, kClass));
            bool const erased_sets_one = scope.census().erased_bins().raw() == 1;
            // The class 4 is the one class of the heap of this thread, so the
            // bin holds each block of the census.  One more allocation than
            // the bin holds takes the refill of the empty bin.
            std::size_t const binned = scope.census().binned_blocks().raw();
            ::fixy::FixedList<alloc::AddressWord, kMostWords> words{};
            for (std::size_t step = 0; step <= binned; ++step) {
                static_cast<void>(words.append(allocate_raw(state, kClass)).expect("the list holds each word"));
            }
            bool const refill_clears = scope.census().erased_bins().raw() == 0;
            for (alloc::AddressWord const word : words.view()) {
                release_raw(state, kClass, word);
            }
            bool const erased_sets_again = scope.census().erased_bins().raw() == 1;
            scope.flush_bins();
            bool const flush_clears = scope.census().erased_bins().raw() == 0;
            return local_sets_none && erased_sets_one && refill_clears && erased_sets_again && flush_clears;
        });
    });
    CRUCIBLE_TEST_ASSERT(test, is_sound);
    pass(test, "  erased_mark_follows_the_releases: PASSED\n");
}

// The class of the chain of local blocks, its bin capacity, and the local
// releases of the chain: one bin and a half, so the second flush gives back
// the half that the first flush kept.
constexpr alloc::SizeClass kChainClass = alloc::SizeClass::constant<2>();
constexpr std::size_t kChainCapacity = alloc::bin_capacity(kChainClass);
constexpr std::size_t kChainBlocks = 3 * kChainCapacity / 2;

// The state of the releases of a chain: the local releases so far, and the
// bad word that the erased release gives after kChainCapacity / 2 of them.
struct ChainReleases {
    std::size_t released = 0;
    alloc::AddressWord bad_word{};
};

// Holds depth local blocks of the chain class in the frames of the calls,
// then releases them, the deepest first.  After half a bin of local
// releases, the erased release gives the bad word, so the word lies in the
// newer half of the bin at the first flush, and in the older half at the
// second one.  Complexity: depth frames.
template <class Scope>
void release_chain(Scope& scope, std::size_t depth, ChainReleases& releases) noexcept {
    auto block = scope.template allocate<kChainClass>();
    if (depth > 1) release_chain(scope, depth - 1, releases);
    if (releases.released == kChainCapacity / 2) release_raw(alloc::current_heap(), kChainClass, releases.bad_word);
    scope.release(std::move(block));
    ++releases.released;
}

// A bad word of the erased release among local blocks: the bin keeps its
// mark through the flush that keeps the word, and the next flush checks the
// word and ends the process.  The word lies 16 bytes inside a block of 32
// bytes that the test holds.
void erased_word_among_local_blocks_dies_at_a_flush(TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            static_cast<void>(
                heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept {
                    alloc::AddressWord const held = allocate_raw(alloc::current_heap(), kChainClass);
                    scope.flush_bins();
                    ChainReleases releases{.released = 0,
                                           .bad_word = alloc::AddressWord{static_cast<std::uint64_t>(held) + 16}};
                    release_chain(scope, kChainBlocks, releases);
                    return 0;
                }));
        },
        "which is not the first byte of a slot");
    pass(test, "  erased_word_among_local_blocks_dies_at_a_flush: PASSED\n");
}

// The types of a local box give each block back one time, and only an opt-out region
// ends a box a second time.  A build with AddressSanitizer takes and gives the block
// of a place through the raw doors, so its allocator reports the second release and
// ends the child.  No build without a sanitizer finds it (the local box of
// foundation/heap/HeapScope.h), so the test runs only where the report comes.
#if defined(__SANITIZE_ADDRESS__)
void second_end_of_a_local_box_is_reported(TestRunnerCtx const& test) {
    auto child =
        ::fixy::process::spawn_child(test, [] noexcept {
            static_cast<void>(
                heap::mint_heap_scope(::foundation::effects::testing::test().alloc, [](auto& scope) noexcept -> int {
                    auto box = ::fixy::mint_box<int>(scope.place(), 7);
                    using Local = decltype(box);
                    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[local-box-ends-two-times]: the region ends a box by hand, so its frame ends it again")
                    box.~Local();
                    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
                    return 0;
                }));
        }).expect("the test starts a child");
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child)).expect("the test waits for its child");
    bool const is_reported =
        !report.is_exit_with(0)
        && ::fixy::find(report.output(), ::fixy::TextView{"SUMMARY: AddressSanitizer: double-free"}).is_some();
    if (!is_reported) {
        ::fixy::report(::fixy::Sink::Err, "the child ended with no report, and it wrote: {}\n", report.output());
    }
    CRUCIBLE_TEST_ASSERT(test, is_reported);
    pass(test, "  second_end_of_a_local_box_is_reported: PASSED\n");
}
#endif

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    scope_gives_and_takes_blocks(test);
    two_scopes_name_one_heap(test);
    moved_block_releases(test);
    old_name_of_a_block_ends_the_process(test);
    block_at_address_zero_ends_the_process(test);
    erased_mark_follows_the_releases(test);
    erased_word_among_local_blocks_dies_at_a_flush(test);
#if defined(__SANITIZE_ADDRESS__)
    second_end_of_a_local_box_is_reported(test);
#endif
    pass(test, "test_heap_scope: PASSED\n");
    return 0;
}
