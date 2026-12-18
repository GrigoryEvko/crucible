// What fixy/handle/PublishCommit.h claims, checked.
//
// The cell is a counter that only the publishing stage bumps.  Each write
// takes the proof of the one writer that the token of that stage makes, so
// code with no token cannot bump it (neg_handle_publish_commit_bump_outside_auth).
// The load that a reader spins on is acquire, and the bump is a release store,
// so a reader that sees a count sees every write the publisher made before
// that bump.  That half needs threads to show: readers on threads of their own
// read plain slots that the writer fills before each bump.  Under
// ThreadSanitizer, a missing order of the cell is a data race of the slots.

#include <fixy/handle/PublishCommit.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <atomic>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace h = fixy::handle;

namespace {

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

struct CommitTag {};

class PublishingStage;

// The token of the one writer.  Its constructor is private, and the stage
// mints it, so no other thread holds one (the build of a token of
// foundation/Transfer.h).  The stage gives the token to one thread for the
// life of the stage, so the holder of the token is the one writer of the
// count, and the token makes the proof of that writer.
class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] Publisher final {
    Publisher() noexcept {}
    friend class PublishingStage;

public:
    Publisher(Publisher const&) = delete("a publisher token names the one writer of the cell");
    Publisher& operator=(Publisher const&) = delete("a publisher token names the one writer of the cell");
    ~Publisher() = default;

    [[nodiscard]] ::foundation::SoleWriterProof<Publisher, CommitTag> prove_sole_writer() const noexcept {
        return ::foundation::SoleWriterProof<Publisher, CommitTag>{};
    }
};

using Cell = h::PublishCommitCell<CommitTag, Publisher>;

// The stage that publishes.  One atomic exchange gives its token to one
// thread for the life of the stage, and a second claim ends the process.
class PublishingStage {
public:
    [[nodiscard]] Publisher claim_publisher() noexcept {
        if (is_claimed_.exchange_acq_rel(true)) ::foundation::core::fatal("a second claim of the publisher token");
        return Publisher{};
    }

private:
    ::foundation::core::Atomic<bool> is_claimed_{false};
};

// The bumps of the race, and the readers that watch them.
inline constexpr std::size_t kBumps = 4096;
inline constexpr std::size_t kReaders = 4;

// The plain slots of the side effects of the race.  The writer fills slot k
// with k + 1 before its bump to the count k + 1.
using Slots = ::fixy::FixedArray<std::uint64_t, kBumps>;

static_assert(std::is_same_v<Cell::tag_type, CommitTag>);
static_assert(std::is_same_v<Cell::write_auth_type, Publisher>);
static_assert(std::is_same_v<Cell::writer_proof_type, ::foundation::SoleWriterProof<Publisher, CommitTag>>);
static_assert(alignof(Cell) == 64, "the counter must sit on a cache line of its own");
static_assert(!std::is_copy_constructible_v<Cell> && !std::is_move_constructible_v<Cell>);
static_assert(std::is_trivially_destructible_v<Cell>);
// The count is a cell of the Atomic family, so two threads can use the cell
// at the same time.
static_assert(::foundation::transfer::Synchronized<Cell>);

// The two reads are named for their order.  No read takes the order as an
// argument, because a release order is undefined for a load.
template <typename C>
concept ReadsWithAnOrderArgument = requires(C const& cell) { cell.load(std::memory_order_release); };
static_assert(!ReadsWithAnOrderArgument<Cell>);

// The token is no proof: each write takes the proof that the token makes.
template <typename C>
concept BumpsWithTheToken = requires(C& cell, Publisher const& token) { cell.bump(token); };
static_assert(!BumpsWithTheToken<Cell>);

void a_fresh_cell_reads_zero(TestRunnerCtx const& test) {
    Cell const cell;
    PublishingStage stage{};
    Publisher const auth = stage.claim_publisher();
    CRUCIBLE_TEST_ASSERT(test, cell.load_acquire() == 0);
    CRUCIBLE_TEST_ASSERT(test, cell.peek_relaxed(auth.prove_sole_writer()) == 0);
    pass(test, "  a_fresh_cell_reads_zero: PASSED\n");
}

void the_writer_counts(TestRunnerCtx const& test) {
    Cell cell;
    PublishingStage stage{};
    Publisher const auth = stage.claim_publisher();
    CRUCIBLE_TEST_ASSERT(test, cell.bump(auth.prove_sole_writer()) == 0);
    CRUCIBLE_TEST_ASSERT(test, cell.bump_by(auth.prove_sole_writer(), 3) == 1);
    CRUCIBLE_TEST_ASSERT(test, cell.peek_relaxed(auth.prove_sole_writer()) == 4);
    CRUCIBLE_TEST_ASSERT(test, cell.load_acquire() == 4);
    pass(test, "  the_writer_counts: PASSED\n");
}

// One writer bumps the count kBumps times, and fills a slot before each bump.
// Each reader reads the count until it reaches kBumps, and reads the slot of
// the last bump that each count publishes, with no fence of its own.  The
// acquire load of the count makes the plain read of the slot see the value.
// A reader gives the count of the slots that it read wrong, and the writer
// gives the count of the bumps that did not give the count before them.
template <std::size_t... Readers>
void readers_see_each_published_slot(TestRunnerCtx const& test, std::index_sequence<Readers...> /*readers*/) {
    Cell cell;
    PublishingStage stage{};
    Slots slots{};
    auto const reader = [&cell, &slots] noexcept {
        std::uint64_t wrong = 0;
        std::uint64_t seen = 0;
        while (seen < kBumps) {
            seen = cell.load_acquire();
            if (seen == 0) {
                CRUCIBLE_SPIN_PAUSE;
                continue;
            }
            auto const last = ::fixy::Index<kBumps>::check(seen - 1).expect("the writer bumps at most kBumps times");
            if (slots.at(last) != seen) ++wrong;
        }
        return wrong;
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto values = ::fixy::thread::run_joined_raw_probe(
                      bg, test, "the readers read plain slots that the count publishes",
                      ::fixy::thread::ThreadOptions{}, (static_cast<void>(Readers), auto{reader})...,
                      [&cell, &stage, &slots] noexcept {
                          Publisher const auth = stage.claim_publisher();
                          std::uint64_t wrong = 0;
                          for (::fixy::Index<kBumps> const index : ::fixy::IndexRange<kBumps>{}) {
                              slots.set(index, index.raw() + 1);
                              if (cell.bump(auth.prove_sole_writer()) != index.raw()) ++wrong;
                          }
                          return wrong;
                      })
                      .expect("the host starts the threads of the test");
    CRUCIBLE_TEST_ASSERT(test, ((values.at(::fixy::index<Readers>()) == 0) && ...));
    CRUCIBLE_TEST_ASSERT(test, values.at(::fixy::index<kReaders>()) == 0);
    CRUCIBLE_TEST_ASSERT(test, cell.load_acquire() == kBumps);
    pass(test, "  readers_see_each_published_slot: PASSED for {} readers and {} bumps\n", kReaders, kBumps);
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    a_fresh_cell_reads_zero(test);
    the_writer_counts(test);
    readers_see_each_published_slot(test, std::make_index_sequence<kReaders>{});
    pass(test, "test_handle_publish_commit: PASSED\n");
    return 0;
}
