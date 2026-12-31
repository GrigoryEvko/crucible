// A read of the newest region finds the region in the slot, also while the publish stage gives a
// publication (crucible/PublicationSlot.h).
//
// Two programs:
//   - A stage that forks at each step inside its give.  The child has no stage that goes on, so
//     its slot stays as the fork found it.  The child reads and takes the last whole publication.
//   - A Vigil whose program gives equal iterations.  The pipeline publishes one region again and
//     again, and each read of the foreground beside it gives that region.
//
// test/model/test_model_publication_slot.cpp walks each order of the two threads of a slot.

#include <crucible/PublicationSlot.h>
#include <crucible/TraceRing.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <foundation/SoleWriterProof.h>

#include "vigil_dispatch.h"
#include "vigil_harness.h"

#include <cstdint>
#include <utility>

using namespace crucible;

namespace {

namespace fp = ::fixy::process;
using test_vigil_dispatch::make_op;
using test_vigil_dispatch::NUM_OPS;
using test_vigil_dispatch::OpData;

// A child that waits for nothing ends in some milliseconds.
constexpr fp::WaitLimit kLimit{std::uint32_t{20000}};

// A stage that runs a body each time that it proves itself.  A give proves itself before each
// store into its entry, so the body runs between the steps of the give.
class SteppedStage final {
public:
    using AtStep = ::fixy::CallRef<void() noexcept>;

    template <class Body>
    explicit SteppedStage(Body& at_step) noexcept : at_step_{at_step} {}

    template <class Role>
    [[nodiscard]] ::foundation::SoleWriterProof<SteppedStage, Role> prove_sole_writer() const noexcept {
        at_step_();
        return {};
    }

private:
    AtStep at_step_;
};

struct NamedRegion final {
    uint64_t name = 0;
};

// The number of a publication, from 1.
struct NumberTerms final {
    uint64_t number = 0;
};

struct SteppedParts final {
    using Stage = SteppedStage;
    using Stored = NamedRegion;
    using Terms = NumberTerms;
};
using SteppedSlot = PublicationSlot<SteppedParts>;

// The steps of one give that run the body of the stage.
constexpr uint32_t kStepsOfOneGive = 2;

// The publication has the number, and the region that the number selects.
[[nodiscard]] bool is_publication(::fixy::Option<SteppedSlot::Publication> const& read, uint64_t number) noexcept {
    return read.match(
        [number](SteppedSlot::Publication const& publication) noexcept {
            return publication.terms.number == number && publication.stored->name == number % 3;
        },
        [] noexcept { return false; });
}

// Checks the slot in a child whose fork came inside a give, after given whole publications.
void check_slot_of_a_child(SteppedSlot& slot, uint64_t given) noexcept {
    CRUCIBLE_FATAL_INVARIANT(slot.has_region() == (given != 0));
    if (given == 0) {
        CRUCIBLE_FATAL_INVARIANT(slot.look().is_none() && slot.take().is_none());
        return;
    }
    CRUCIBLE_FATAL_INVARIANT(is_publication(slot.look(), given) && "a look finds the last whole publication");
    CRUCIBLE_FATAL_INVARIANT(is_publication(slot.take(), given) && "a take gives the last whole publication");
    CRUCIBLE_FATAL_INVARIANT(!slot.has_region() && slot.look().is_none() && slot.take().is_none());
}

void test_a_child_of_a_fork_inside_a_give_reads_the_slot() {
    constexpr uint64_t kGives = 5;
    ::fixy::FixedArray<NamedRegion, 3> const regions{NamedRegion{.name = 0}, NamedRegion{.name = 1},
                                                     NamedRegion{.name = 2}};
    SteppedSlot slot{};
    uint64_t given = 0;
    uint32_t steps = 0;
    auto fork_here = [&slot, &given, &steps]() noexcept {
        ++steps;
        const auto check_here = [&slot, &given]() noexcept { check_slot_of_a_child(slot, given); };
        fp::Child child = fp::spawn_child(kTest, check_here).expect("the test starts a child");
        fp::ChildReport const report = fp::wait_within(std::move(child), kLimit).expect("the test waits for its child");
        if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "the child wrote:\n{}\n", report.output());
        CRUCIBLE_FATAL_INVARIANT(report.is_exit_with(0));
    };
    SteppedStage const stage{fork_here};
    for (uint64_t number = 1; number <= kGives; ++number) {
        NamedRegion const& region = *regions.view().get(number % 3).expect("a rest of three is below three");
        slot.give(stage, ::fixy::erase_brand(::fixy::to(region)), NumberTerms{.number = number});
        given = number;
        CRUCIBLE_TEST_ASSERT(kTest, is_publication(slot.look(), number));
    }
    CRUCIBLE_TEST_ASSERT(kTest, steps == kGives * kStepsOfOneGive);
    ::fixy::check::pass(kTest, "  test_a_child_of_a_fork_inside_a_give: PASSED\n");
}

// The op of a program.  Two programs have no op in common.
[[nodiscard]] OpData op_of(uint32_t program, uint32_t op) {
    OpData made = make_op(0, op);
    made.entry.schema_hash = SchemaHash{made.entry.schema_hash.raw() + uint64_t{program} * 0x10000};
    return made;
}

void record_ops(Vigil& vigil, uint32_t program, uint32_t count) {
    for (uint32_t op = 0; op < count; ++op) {
        OpData const made = op_of(program, op % NUM_OPS);
        static_cast<void>(crucible::test::record_synthetic(vigil, made.entry, made.metas, made.n_metas));
    }
}

// The hash of the newest region, or zero for none.
[[nodiscard]] ContentHash read_newest(Vigil& vigil) {
    return vigil
        .with_active_region(vigil.mint_producer_context(),
                            [](RegionNode const& region) noexcept { return region.content_hash; })
        .value_or(ContentHash{});
}

// Records equal iterations of a program whose region is in the slot, and reads the newest region
// after each op.  The trace ring is empty before them and has room for all of them, so it refuses
// no op at each pace of the pipeline.  An iteration that lost an op would have another region.
void read_beside_equal_iterations(Vigil& vigil, uint32_t program) {
    constexpr uint32_t kIterations = 8000;
    static_assert(kIterations * NUM_OPS <= TraceRing::CAPACITY);
    ContentHash const wanted = read_newest(vigil);
    CRUCIBLE_TEST_ASSERT(kTest, static_cast<bool>(wanted) && vigil.has_pending_region());
    uint32_t wrong = 0;
    for (uint32_t iteration = 0; iteration < kIterations; ++iteration) {
        for (uint32_t op = 0; op < NUM_OPS; ++op) {
            OpData const made = op_of(program, op);
            CRUCIBLE_TEST_ASSERT(kTest, crucible::test::record_synthetic(vigil, made.entry, made.metas, made.n_metas));
            wrong += read_newest(vigil) == wanted ? 0U : 1U;
        }
    }
    while (!vigil.flush_complete())
        wrong += read_newest(vigil) == wanted ? 0U : 1U;
    if (wrong != 0) ::fixy::report(::fixy::Sink::Err, "{} reads gave another region or none\n", wrong);
    CRUCIBLE_TEST_ASSERT(kTest, wrong == 0 && "a read missed the region in the slot");
}

// The foreground took no region before, so a read that misses the slot gives none.
void test_a_read_finds_the_region_that_the_stage_gives_again() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    record_ops(vigil, 0, 3 * NUM_OPS);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    read_beside_equal_iterations(vigil, 0);
    ::fixy::check::pass(kTest, "  test_a_read_finds_the_region_that_the_stage_gives_again: PASSED\n");
}

// The foreground took the region of an earlier program, which diverged.  A read that misses the
// slot gives that one.
void test_a_read_beside_a_give_does_not_go_back_to_a_diverged_region() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    record_ops(vigil, 0, 3 * NUM_OPS + IterationDetector::K);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    ContentHash const earlier = read_newest(vigil);
    test_vigil_dispatch::align_and_activate(vigil, 0);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.is_compiled());
    OpData const foreign = op_of(1, 0);
    static_cast<void>(crucible::test::dispatch_synthetic(vigil, foreign.entry, foreign.metas, foreign.n_metas));
    CRUCIBLE_TEST_ASSERT(kTest, !vigil.is_compiled());
    record_ops(vigil, 1, 4 * NUM_OPS);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    CRUCIBLE_TEST_ASSERT(kTest, read_newest(vigil) != earlier);
    read_beside_equal_iterations(vigil, 1);
    ::fixy::check::pass(kTest, "  test_a_read_beside_a_give_does_not_go_back: PASSED\n");
}

}  // namespace

#include "test_vigil_dispatch_ops.cpp"

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_publication_slot:\n");
    // The children come first, while the process has one thread.
    test_a_child_of_a_fork_inside_a_give_reads_the_slot();
    test_a_read_finds_the_region_that_the_stage_gives_again();
    test_a_read_beside_a_give_does_not_go_back_to_a_diverged_region();
    ::fixy::check::pass(kTest, "test_publication_slot: all tests passed\n");
    return 0;
}
