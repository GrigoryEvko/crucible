// The entry and the exit of a forward of test_vigil_dispatch: a region is one
// forward, and the ops of the program between two forwards go to the ring and
// touch no region.  Each forward ends with a flush, so no test depends on the
// speed of the background thread.

#include "vigil_dispatch.h"

#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "vigil_harness.h"

#include <cstdint>

using namespace crucible;

namespace test_vigil_dispatch {

namespace {

// Whether the front end marks the exits of its forwards.
enum class Exits : uint8_t {
    Marked,
    Unmarked,
};

// The branch of a forward with two branches after its common ops, and the count
// of the common ops and of the ops of each branch.
enum class Branch : uint8_t {
    First,
    Second,
};
constexpr uint32_t BRANCH_OPS = 600;

// What the program marks right after the exit of a forward, before its next op.
enum class AfterExit : uint8_t {
    // The step of an optimizer: an evaluation ended before a training step.
    Step,
    // The entry of another model.
    Entry,
    // A forward of another model with no op, and then a step.
    EmptyForwardAndStep,
    // The end of the Vigil, while the exit waits for an op.
    End,
};

// Whether the background thread takes the ops of a forward before the next one.
enum class Flush : uint8_t {
    Yes,
    No,
    // As Yes, and the thread gets time to publish a region after the first op too.
    AfterFirstOp,
};

// The three ways of the forward of run_reads to read its tensors.  Each one has
// the same ops, and each op has the same schema and the same layout.
enum class Reads : uint8_t {
    // The last op reads the buffer that each op before it read.
    OneBuffer,
    // The last op reads a second buffer.
    TwoBuffers,
    // The third op reads the result of the second op, and not of the first.
    OtherResult,
};
constexpr uint32_t READ_OPS = 4;

// The ops of one round of run_loop.  The detector reports the loop at the last of LOOP_REPORT_OPS
// ops: two rounds and the window after them.  A test that waits for the region of the loop gives no
// op more.  When the program is slow, the region comes before its next op, which takes the region,
// and then no region is pending.  LOOP_REST_OPS more ops end that round.
constexpr uint32_t LOOP_OPS = 6;
constexpr uint32_t LOOP_REPORT_OPS = 2 * LOOP_OPS + IterationDetector::K;
constexpr uint32_t LOOP_REST_OPS = LOOP_OPS - IterationDetector::K;

// Whether the front end watches a forward, as it does for a prepare.
enum class Watch : uint8_t {
    Off,
    On,
};

// A program that calls a wrapped module: forwards of make_op, and other ops
// between them.  It gives each op its marks first, as the front end does.
class Program {
public:
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

    // Runs the first count ops of a forward, and gives how many of them
    // replayed.
    uint32_t run_forward(uint32_t count = NUM_OPS, ForwardExit exit = ForwardExit::returned,
                         Exits exits = Exits::Marked) {
        vigil.mark_forward_entry(context(), IterationDetector::ModelNumber{0});
        uint32_t compiled = 0;
        for (uint32_t position = 0; position < count; ++position)
            compiled += give(forward_op(position)).is_compiled() ? 1u : 0u;
        ++iteration_;
        if (exits == Exits::Marked) vigil.mark_forward_exit(context(), IterationDetector::ModelNumber{0}, exit);
        flush();
        return compiled;
    }

    // Runs a forward of BRANCH_OPS common ops and BRANCH_OPS ops of a branch,
    // and gives how many of them replayed.  Each op writes a tensor of its own.
    uint32_t run_branch(Branch branch) {
        vigil.mark_forward_entry(context(), IterationDetector::ModelNumber{0});
        uint32_t compiled = 0;
        for (uint32_t position = 0; position < 2 * BRANCH_OPS; ++position)
            compiled += give(branch_op(branch, position)).is_compiled() ? 1u : 0u;
        ++iteration_;
        vigil.mark_forward_exit(context(), IterationDetector::ModelNumber{0}, ForwardExit::returned);
        flush();
        return compiled;
    }

    // Runs a forward of a model with a number, and one other op after it.  The
    // flush after that op covers the exit too, and a flush right after an exit
    // does not (BackgroundThread::note_exit).  So the region of the forward is
    // there in the next round.  Flush::No runs the forward alone.  kind names the
    // ops of the model, so two models of one kind have one architecture.  Gives
    // how many of the ops of the forward replayed.
    uint32_t run_model(uint8_t number, uint32_t kind, uint32_t count, Flush flushes = Flush::Yes) {
        const IterationDetector::ModelNumber model{number};
        vigil.mark_forward_entry(context(), model);
        uint32_t compiled = 0;
        for (uint32_t position = 0; position < count; ++position) {
            OpData op = forward_op(position);
            op.entry.schema_hash = SchemaHash{op.entry.schema_hash.raw() + 0x1000 * kind};
            compiled += give(op).is_compiled() ? 1u : 0u;
            for (uint32_t tries = 0; flushes == Flush::AfterFirstOp && position == 0 && tries < 64; ++tries)
                if (!vigil.has_pending_region()) flush();
        }
        ++iteration_;
        vigil.mark_forward_exit(context(), model, ForwardExit::returned);
        if (flushes != Flush::No) (void)run_other_ops(1);
        return compiled;
    }

    // Runs a forward of a model as run_model does, with a watch of its outputs
    // that starts before the entry.  Gives how many of its outputs the watch
    // knows.
    uint32_t run_watched_model(uint8_t number, uint32_t kind, uint32_t count) {
        const uint32_t iteration = iteration_;
        vigil.start_output_watch(context());
        (void)run_model(number, kind, count);
        vigil.end_output_watch(context());
        uint32_t known = 0;
        for (uint32_t position = 0; position < count; ++position)
            known += vigil.find_watched_slot(context(), storage_key(make_meta(fake_ptr(iteration, position)))).is_some()
                       ? 1u
                       : 0u;
        return known;
    }

    // Runs a forward of READ_OPS ops that read their tensors in one of three
    // ways, and one other op after it.  Gives how many of its ops replayed.
    uint32_t run_reads(Reads reads, Watch watch = Watch::Off) {
        const IterationDetector::ModelNumber model{0};
        if (watch == Watch::On) vigil.start_output_watch(context());
        vigil.mark_forward_entry(context(), model);
        uint32_t compiled = 0;
        for (uint32_t position = 0; position < READ_OPS; ++position) {
            TraceRing::Entry entry{};
            entry.schema_hash = SchemaHash{0x40000 + position};
            entry.shape_hash = ShapeHash{0x400};
            entry.num_inputs = 2;
            entry.num_outputs = 1;
            (void)vigil.take_entry_marks(context());
            const DispatchResult result =
                crucible::test::dispatch_synthetic(vigil, entry, metas_of_read(reads, position), 3);
            compiled += result.is_compiled() ? 1u : 0u;
        }
        ++iteration_;
        vigil.mark_forward_exit(context(), model, ForwardExit::returned);
        if (watch == Watch::On) vigil.end_output_watch(context());
        (void)run_other_ops(1);
        return compiled;
    }

    // True when the next forward of the model replays a region.  The Vigil then lends the
    // region with that hash, from the context or from the cache, and none else.
    [[nodiscard]] bool has_region(uint8_t number) {
        const IterationDetector::ModelNumber model{number};
        const ContentHash hash = vigil.find_region_of_model(context(), model);
        const bool is_right = vigil
                                  .with_region_of_model(context(), model,
                                                        [hash](RegionNode const& region) noexcept {
                                                            return region.content_hash == hash && region.num_ops() != 0;
                                                        })
                                  .match([hash](bool is_same) noexcept { return is_same && bool{hash}; },
                                         [hash] noexcept { return !hash; });
        CRUCIBLE_FATAL_INVARIANT(is_right);
        return bool{hash};
    }

    // Runs count ops that no earlier op equals, and gives how many of them went
    // to the ring.
    uint64_t run_other_ops(uint32_t count) {
        const uint64_t before = vigil.ring_total_produced();
        for (uint32_t op = 0; op < count; ++op) {
            OpData other = make_op(iteration_, 0);
            other.entry.schema_hash = SchemaHash{0xE000 + other_ops_++};
            CRUCIBLE_TEST_ASSERT(kTest, give(other).is_record());
        }
        flush();
        return vigil.ring_total_produced() - before;
    }

    // Runs the same ops after each forward, such as the ones of a loss.
    void run_loss(uint32_t count) {
        for (uint32_t op = 0; op < count; ++op) {
            OpData loss = make_op(iteration_, op % NUM_OPS);
            loss.entry.schema_hash = SchemaHash{0xF000 + op};
            (void)give(loss);
        }
        flush();
    }

    // Runs the next count ops of a loop with no mark, such as the fill of the weights, whose
    // round has LOOP_OPS ops.  Gives how many of them replayed.
    uint32_t run_loop(uint32_t count, Flush flushes = Flush::Yes) {
        uint32_t compiled = 0;
        for (uint32_t op = 0; op < count; ++op) {
            OpData fill = make_op(iteration_, loop_place_);
            fill.entry.schema_hash = SchemaHash{0xF800 + loop_place_};
            compiled += give(fill).is_compiled() ? 1u : 0u;
            if (++loop_place_ == LOOP_OPS) {
                loop_place_ = 0;
                ++iteration_;
            }
        }
        if (flushes != Flush::No) flush();
        return compiled;
    }

    // The count of the ops of the newest region, or 0 with no region.
    [[nodiscard]] uint32_t region_ops() {
        return vigil.with_active_region(context(), [](RegionNode const& region) noexcept { return region.num_ops(); })
            .value_or(0);
    }

    // The count of the slots of the plan of the newest region, or 0 with no
    // region.
    [[nodiscard]] uint32_t region_slots() {
        return vigil
            .with_active_region(context(),
                                [](RegionNode const& region) noexcept {
                                    return region.plan.expect("the region of a loop has a plan")->num_slots();
                                })
            .value_or(0);
    }

    // True when the first input of the region, which no op of it makes, has the
    // storage that the last forward gave it.
    [[nodiscard]] bool has_external_storage() {
        const SlotId slot = vigil
                                .with_active_region(context(),
                                                    [](RegionNode const& region) noexcept {
                                                        return *region.op_at(0).input_slot_ids().get(0).expect(
                                                            "the first op reads one tensor");
                                                    })
                                .expect("a region follows some forwards");
        return vigil.read_external_data(context(), slot).is_some();
    }

    [[nodiscard]] VigilFgCtx context() { return vigil.mint_producer_context(); }

private:
    // Op position of the forward.  The first one reads a tensor of the caller.
    [[nodiscard]] OpData forward_op(uint32_t position) const {
        OpData op = make_op(iteration_, position);
        if (position != 0) return op;
        const TensorMeta output = op.metas.at(::fixy::index<0>());
        op.metas = {make_meta(fake_ptr(iteration_, NUM_OPS)), output};
        op.entry.num_inputs = 1;
        op.n_metas = 2;
        return op;
    }

    // Op position of a forward with a branch: it reads the tensor of the op
    // before it.  The addresses of an iteration do not overlap, because each
    // iteration of fake_ptr has room for 256 ops.
    [[nodiscard]] OpData branch_op(Branch branch, uint32_t position) const {
        const auto address_of = [first = iteration_ * 16](uint32_t op) { return fake_ptr(first, op); };
        const bool is_common = position < BRANCH_OPS;
        OpData op{};
        op.entry.schema_hash = SchemaHash{is_common                 ? 0x10000 + position
                                          : branch == Branch::First ? 0x20000 + position
                                                                    : 0x30000 + position};
        op.entry.shape_hash = ShapeHash{0x300};
        op.entry.num_inputs = 1;
        op.entry.num_outputs = 1;
        op.metas = {make_meta(address_of(position)), make_meta(address_of(position + 1))};
        op.n_metas = 2;
        return op;
    }

    // The two inputs and the output of op position of run_reads.  Ops 0 and 1
    // read the source and the buffer low.  Op 2 reads the result of op 0 and low.
    // Op 3 reads the result of op 2, and a view of low at an offset.  So one
    // storage has two data pointers.
    [[nodiscard]] ::fixy::FixedArray<TensorMeta, 3> metas_of_read(Reads reads, uint32_t position) const {
        // The place of the buffers past each iteration of the test, and the first
        // place of the second buffer.  The view starts one place after the first
        // byte of its buffer, and a place of fake_ptr holds 1,024 floats.
        constexpr uint32_t BUFFERS = 4000;
        constexpr uint32_t HIGH = 8;
        const TensorMeta low = make_meta(fake_ptr(BUFFERS, 0));
        const auto result_of = [this](uint32_t op) { return make_meta(fake_ptr(iteration_, op)); };
        if (position < 2) return {make_meta(fake_ptr(iteration_, READ_OPS)), low, result_of(position)};
        if (position == 2) return {result_of(reads == Reads::OtherResult ? 1 : 0), low, result_of(position)};
        TensorMeta view = make_meta(fake_ptr(BUFFERS, (reads == Reads::TwoBuffers ? HIGH : 0) + 1));
        view.storage_offset = 1024;
        view.set_flags(crucible::meta_flags::IS_VIEW);
        return {result_of(2), view, result_of(position)};
    }

    [[nodiscard]] DispatchResult give(OpData const& op) {
        (void)vigil.take_entry_marks(context());
        return crucible::test::dispatch_synthetic(vigil, op.entry, op.metas, op.n_metas);
    }

    void flush() { CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok()); }

    uint32_t iteration_ = 0;
    // The place of the next op of run_loop in its round.
    uint32_t loop_place_ = 0;
    uint64_t other_ops_ = 0;
};

}  // namespace

// The region of a loop is the forward alone, although the ops after it change
// each time.  From the fourth forward on each op replays.  Each other op goes
// to the ring, and none of them is a divergence.
void test_a_region_is_one_forward() {
    Program program{};
    for (uint32_t call = 0; call < 12; ++call) {
        const uint32_t compiled = program.run_forward();
        if (call >= 4) CRUCIBLE_TEST_ASSERT(kTest, compiled == NUM_OPS);
        CRUCIBLE_TEST_ASSERT(kTest, program.run_other_ops(call % 5) == call % 5);
        if (call >= 4) CRUCIBLE_TEST_ASSERT(kTest, program.vigil.is_compiled());
    }
    CRUCIBLE_TEST_ASSERT(kTest, program.region_ops() == NUM_OPS);
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.compiled_iterations() >= 8);
    ::fixy::check::pass(kTest, "  test_a_region_is_one_forward: PASSED\n");
}

// A forward that its region replays puts no op into the ring, so neither its
// exit nor the flush after it wakes the drain stage.  A replay that a raised
// exception ends pays no wake too.  The pause before each forward lets the drain
// sleep, because an ask of a drain that is awake pays no wake.  No assert depends
// on the length of the pause.
void test_a_replayed_forward_wakes_no_drain() {
    constexpr auto kNondet = ::foundation::effects::testing::test().nondet;
    constexpr uint64_t kPauseNanos = 3000000;
    const auto pause = ::fixy::time::mint_bounded_sleep<kPauseNanos>(kTest);
    Program program{};
    for (uint32_t call = 0; call < 5; ++call)
        (void)program.run_forward();
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.is_compiled());
    const uint64_t recorded = program.vigil.ring_total_produced();
    const uint32_t wakes = program.vigil.drain_wakes(kNondet);
    for (uint32_t call = 0; call < 10; ++call) {
        static_cast<void>(pause.sleep_for(kPauseNanos));
        CRUCIBLE_TEST_ASSERT(kTest, program.run_forward() == NUM_OPS);
        static_cast<void>(pause.sleep_for(kPauseNanos));
        CRUCIBLE_TEST_ASSERT(kTest, program.run_forward(3, ForwardExit::raised) == 3);
    }
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.ring_total_produced() == recorded);
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.drain_wakes(kNondet) == wakes);
    ::fixy::check::pass(kTest, "  test_a_replayed_forward_wakes_no_drain: PASSED\n");
}

// A forward of fewer ops than an alignment reads replays too.
void test_a_region_of_one_op_is_one_forward() {
    for (const uint32_t count : ::fixy::FixedArray<uint32_t, 2>{1u, 3u}) {
        Program program{};
        uint32_t compiled = 0;
        for (uint32_t call = 0; call < 10; ++call) {
            compiled = program.run_forward(count);
            (void)program.run_other_ops(2);
        }
        CRUCIBLE_TEST_ASSERT(kTest, compiled == count && program.region_ops() == count);
        CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0);
    }
    ::fixy::check::pass(kTest, "  test_a_region_of_one_op_is_one_forward: PASSED\n");
}

// A forward that raises in the middle leaves its region at the first op.  The
// next whole forward replays each op, and nothing diverged.
void test_a_forward_that_raises_keeps_its_region() {
    Program program{};
    for (uint32_t call = 0; call < 5; ++call)
        (void)program.run_forward();
    for (uint32_t round = 0; round < 3; ++round) {
        CRUCIBLE_TEST_ASSERT(kTest, program.run_forward(3, ForwardExit::raised) == 3);
        CRUCIBLE_TEST_ASSERT(kTest, program.vigil.replay_cursor(program.context()) == 0);
        CRUCIBLE_TEST_ASSERT(kTest, program.run_other_ops(2) == 2);
        CRUCIBLE_TEST_ASSERT(kTest, program.run_forward() == NUM_OPS);
    }
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0 && program.region_ops() == NUM_OPS);
    ::fixy::check::pass(kTest, "  test_a_forward_that_raises_keeps_its_region: PASSED\n");
}

// A region that holds a forward and the ops after it, as a session with no
// exits publishes it, goes to the cache at the first exit.  The region of the
// forward alone follows, and it replays.
void test_a_region_past_the_exit_gives_way() {
    Program program{};
    for (uint32_t call = 0; call < 8; ++call) {
        (void)program.run_forward(NUM_OPS, ForwardExit::returned, Exits::Unmarked);
        program.run_loss(4);
    }
    CRUCIBLE_TEST_ASSERT(kTest, program.region_ops() == NUM_OPS + 4 && program.vigil.is_compiled());
    uint32_t compiled = 0;
    for (uint32_t call = 0; call < 8; ++call) {
        compiled = program.run_forward();
        program.run_loss(4);
    }
    CRUCIBLE_TEST_ASSERT(kTest, program.region_ops() == NUM_OPS && compiled == NUM_OPS);
    ::fixy::check::pass(kTest, "  test_a_region_past_the_exit_gives_way: PASSED\n");
}

// A training iteration holds a forward with an exit, such as the one of a
// frozen model.  The region is the whole iteration of the step marks, and the
// exit does not stop its replay.
void test_an_exit_inside_a_training_iteration_replays_on() {
    Program program{};
    uint32_t compiled = 0;
    for (uint32_t step = 0; step < 8; ++step) {
        program.vigil.mark_iteration_entry(program.context());
        compiled = program.run_forward();
        program.run_loss(6);
    }
    CRUCIBLE_TEST_ASSERT(kTest, program.region_ops() == NUM_OPS + 6 && compiled == NUM_OPS);
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0 && program.vigil.compiled_iterations() >= 3);
    ::fixy::check::pass(kTest, "  test_an_exit_inside_a_training_iteration_replays_on: PASSED\n");
}

// Models that take turns each get their region, and each entry goes on with the
// region of its model.  Two of the models have one architecture, so they share
// a region.  A model that comes later gets its region too, and no forward is a
// divergence.
void test_models_that_take_turns_keep_their_regions() {
    Program program{};
    const auto run_round = [&program](uint32_t model_count) {
        const ::fixy::FixedArray<uint32_t, 4> kinds{1u, 2u, 1u, 3u};
        uint32_t replayed = 0;
        for (uint32_t model = 0; model < model_count; ++model) {
            const uint32_t kind = kinds.at(::fixy::Index<4>::check(model).expect("a model of the test"));
            replayed += program.run_model(::fixy::narrow<uint8_t>(model).expect("four models"), kind, NUM_OPS - kind);
            (void)program.run_other_ops(model);
        }
        return replayed;
    };
    uint32_t replayed = 0;
    for (uint32_t round = 0; round < 16; ++round)
        replayed = run_round(3);
    CRUCIBLE_TEST_ASSERT(kTest, replayed == 3 * NUM_OPS - 4 && program.vigil.diverged_count() == 0);
    for (uint32_t round = 0; round < 16; ++round)
        replayed = run_round(4);
    CRUCIBLE_TEST_ASSERT(kTest, replayed == 4 * NUM_OPS - 7 && program.vigil.diverged_count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, program.has_region(0) && program.has_region(3) && !program.has_region(4));

    // The last model has the shortest region.  A watch that starts before the
    // entry of a longer one still knows each output.
    CRUCIBLE_TEST_ASSERT(kTest, program.run_watched_model(0, 1, NUM_OPS - 1) == NUM_OPS - 1);
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0);

    // The number of a model that ended goes to a model of another kind.  Its
    // first forward meets no region of the old one.
    program.vigil.forget_model(program.context(), IterationDetector::ModelNumber{0});
    CRUCIBLE_TEST_ASSERT(kTest, !program.has_region(0));
    for (uint32_t call = 0; call < 3; ++call)
        replayed = program.run_model(0, 5, NUM_OPS);
    CRUCIBLE_TEST_ASSERT(kTest, replayed == NUM_OPS && program.vigil.diverged_count() == 0);

    // A model ends while its forwards are still in the ring.  Their region
    // comes after the number went to another model, and it is no region of it.
    (void)program.run_model(7, 6, NUM_OPS, Flush::No);
    (void)program.run_model(7, 6, NUM_OPS, Flush::No);
    program.vigil.forget_model(program.context(), IterationDetector::ModelNumber{7});
    (void)program.run_other_ops(1);
    CRUCIBLE_TEST_ASSERT(kTest, !program.has_region(7));
    for (uint32_t call = 0; call < 3; ++call)
        replayed = program.run_model(7, 8, NUM_OPS);
    CRUCIBLE_TEST_ASSERT(kTest, replayed == NUM_OPS && program.vigil.diverged_count() == 0);
    ::fixy::check::pass(kTest, "  test_models_that_take_turns_keep_their_regions: PASSED\n");
}

// The detect stage can take the exit of a forward and the marks after it at one
// point of the stream.  The region of the forward is still one of its model.  The
// exit asks the drain for a batch, so the stage can also take the exit alone.
// test_a_mark_after_an_exit_keeps_the_owner of test_iteration_detector.cpp gives
// the detector the marks at one point each time.
void test_marks_right_after_an_exit_keep_the_region() {
    const IterationDetector::ModelNumber model{0};
    const IterationDetector::ModelNumber other{1};
    for (const AfterExit after : ::fixy::FixedArray<AfterExit, 4>{AfterExit::Step, AfterExit::Entry,
                                                                  AfterExit::EmptyForwardAndStep, AfterExit::End}) {
        Program program{};
        (void)program.run_forward();
        (void)program.run_other_ops(1);
        (void)program.run_forward(NUM_OPS, ForwardExit::returned, Exits::Unmarked);
        program.vigil.mark_forward_exit(program.context(), model, ForwardExit::returned);
        if (after == AfterExit::End) continue;
        if (after != AfterExit::Step) program.vigil.mark_forward_entry(program.context(), other);
        if (after == AfterExit::EmptyForwardAndStep)
            program.vigil.mark_forward_exit(program.context(), other, ForwardExit::returned);
        if (after != AfterExit::Entry) program.vigil.mark_iteration_entry(program.context());
        program.run_loss(1);
        CRUCIBLE_TEST_ASSERT(kTest, program.region_ops() == NUM_OPS && program.vigil.diverged_count() == 0);
    }
    ::fixy::check::pass(kTest, "  test_marks_right_after_an_exit_keep_the_region: PASSED\n");
}

// A model whose ops change for good, such as one that goes from training to
// evaluation, gets a region of its new ops.  The entry must not put the region
// of the old ops back after the divergence, else no forward is recorded in full
// again.  A second model that takes turns with it keeps its region.
void test_a_model_that_changes_gets_a_new_region() {
    for (const bool has_second_model : ::fixy::FixedArray<bool, 2>{false, true}) {
        Program program{};
        uint32_t replayed = 0;
        for (const uint32_t kind : ::fixy::FixedArray<uint32_t, 3>{1u, 2u, 1u}) {
            for (uint32_t call = 0; call < 10; ++call) {
                replayed = program.run_model(0, kind, NUM_OPS);
                if (has_second_model) replayed += program.run_model(1, 3, NUM_OPS);
            }
            CRUCIBLE_TEST_ASSERT(kTest, replayed == (has_second_model ? 2 : 1) * NUM_OPS);
        }
        CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 2);
    }
    ::fixy::check::pass(kTest, "  test_a_model_that_changes_gets_a_new_region: PASSED\n");
}

// A model that now returns before its last ops matches the head of its region,
// and no op diverges.  The region leaves the model at the exit, so the pipeline
// gets the shorter forward, and its region replays.
void test_a_model_that_returns_early_gets_a_new_region() {
    constexpr uint32_t SHORT = NUM_OPS - 2;
    Program program{};
    for (uint32_t call = 0; call < 6; ++call)
        (void)program.run_model(0, 1, NUM_OPS);
    CRUCIBLE_TEST_ASSERT(kTest, program.region_ops() == NUM_OPS && program.has_region(0));
    uint32_t replayed = 0;
    for (uint32_t call = 0; call < 6; ++call)
        replayed = program.run_model(0, 1, SHORT);
    CRUCIBLE_TEST_ASSERT(kTest, replayed == SHORT && program.region_ops() == SHORT);
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0);
    ::fixy::check::pass(kTest, "  test_a_model_that_returns_early_gets_a_new_region: PASSED\n");
}

// The guard of an op holds no storage, so a forward that reads other tensors
// matches the guard of each op of the region.  The replay compares the storages of
// the tensors that no op of the forward made, so the read of a second buffer in the
// place of the first one diverges at its op.  A watched forward also compares the
// results of its ops, so the result of another op is a divergence at the exit.  The
// next forward is then recorded.  The same reads are no divergence, also of a view
// at an offset.
void test_a_watched_forward_compares_its_reads() {
    for (const Reads other : ::fixy::FixedArray<Reads, 2>{Reads::TwoBuffers, Reads::OtherResult}) {
        for (const Watch watch : ::fixy::FixedArray<Watch, 2>{Watch::Off, Watch::On}) {
            Program program{};
            for (uint32_t call = 0; call < 6; ++call)
                (void)program.run_reads(Reads::OneBuffer);
            CRUCIBLE_TEST_ASSERT(kTest, program.run_reads(Reads::OneBuffer, Watch::On) == READ_OPS);
            CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0 && program.has_region(0)
                                            && "the same reads are no divergence");
            // The last op reads the second buffer.
            CRUCIBLE_TEST_ASSERT(kTest, program.run_reads(other, watch)
                                            == (other == Reads::TwoBuffers ? READ_OPS - 1 : READ_OPS));
            const bool is_seen = other == Reads::TwoBuffers || watch == Watch::On;
            CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == (is_seen ? 1u : 0u)
                                            && program.has_region(0) != is_seen
                                            && "other reads are a divergence, and the region leaves the model");
            if (!is_seen) continue;
            CRUCIBLE_TEST_ASSERT(kTest, program.run_reads(other, Watch::On) == 0 && "the next forward is recorded");
            CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 1);
        }
    }
    ::fixy::check::pass(kTest, "  test_a_watched_forward_compares_its_reads: PASSED\n");
}

// A region of two buffers serves a forward that reads one of them two times: a
// plan of the region gets the tensor of the forward for each op.  So one storage
// in two slots is no divergence.
void test_one_storage_in_two_slots_is_no_divergence() {
    Program program{};
    for (uint32_t call = 0; call < 6; ++call)
        (void)program.run_reads(Reads::TwoBuffers);
    CRUCIBLE_TEST_ASSERT(kTest, program.run_reads(Reads::OneBuffer, Watch::On) == READ_OPS);
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0 && program.has_region(0));
    ::fixy::check::pass(kTest, "  test_one_storage_in_two_slots_is_no_divergence: PASSED\n");
}

// Models take turns from their first forward on, and there are more of them than
// the cache holds regions.  Each one replays a whole forward in the rounds that
// waited_regions_ of Vigil.h states: 2, and one for each 8 models.
void test_many_models_in_turns_replay() {
    // Runs some rounds of the models from the model first on, and gives how many
    // of the models replayed a whole forward.
    const auto run_rounds = [](Program& program, uint32_t first, uint32_t models, uint32_t rounds) {
        ::fixy::FixedArray<bool, 24> has_replayed{};
        for (uint32_t round = 0; round < rounds; ++round) {
            for (const ::fixy::Index<24> place : ::fixy::IndexRange<24>{}) {
                if (place.raw() >= models) break;
                const uint32_t model = first + ::fixy::narrow<uint32_t>(place.raw()).expect("a model of the test");
                const uint8_t number = ::fixy::narrow<uint8_t>(model).expect("a model of the test");
                if (program.run_model(number, model, NUM_OPS) == NUM_OPS) has_replayed.set(place, true);
            }
        }
        uint32_t replayed = 0;
        for (const bool did_replay : has_replayed)
            replayed += did_replay ? 1u : 0u;
        return replayed;
    };
    for (const uint32_t models : ::fixy::FixedArray<uint32_t, 3>{9u, 17u, 24u}) {
        Program program{};
        const uint32_t rounds = 2 + (models + RegionCache::CAP - 1) / RegionCache::CAP;
        CRUCIBLE_TEST_ASSERT(kTest, run_rounds(program, 0, models, rounds) == models);
        CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0);
    }

    // Models that wait for their regions come no more, because the program dropped
    // them or their front end has a plan of them.  The end of a model gives its
    // place back at once.  With no word of the end, a later model gets the place
    // when its region finds no place for the second time, one round later.
    for (const uint32_t models : ::fixy::FixedArray<uint32_t, 2>{1u, 24u}) {
        for (const bool tells_the_end : ::fixy::FixedArray<bool, 2>{true, false}) {
            Program program{};
            CRUCIBLE_TEST_ASSERT(kTest, run_rounds(program, 0, RegionCache::CAP, 2) == 0);
            if (tells_the_end) {
                for (uint8_t model = 0; model < RegionCache::CAP; ++model)
                    program.vigil.forget_model(program.context(), IterationDetector::ModelNumber{model});
            }
            const uint32_t rounds = 2 + (models + RegionCache::CAP - 1) / RegionCache::CAP + (tells_the_end ? 0u : 1u);
            CRUCIBLE_TEST_ASSERT(kTest, run_rounds(program, RegionCache::CAP, models, rounds) == models);
            CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0);
        }
    }
    ::fixy::check::pass(kTest, "  test_many_models_in_turns_replay: PASSED\n");
}

// A training iteration runs the ops of a student, the forward of a teacher with
// an exit, and the ops of a loss.  The background cuts an iteration at the first
// op of the next one, so its region comes in the middle of an iteration.  The
// exit of the teacher does not end the alignment there: else the ring holds the
// ops after the exit alone, and they look like a whole iteration.  The student
// is a wrapped module too in some runs, and its forward has a backward, so it
// has no exit.  The teacher runs one or two times.  Then an evaluation loop
// follows, and its region is one forward again, up to the next step.
void test_a_teacher_leaves_its_iteration_whole() {
    for (const uint32_t teacher_calls : ::fixy::FixedArray<uint32_t, 2>{1u, 2u}) {
        for (const bool is_student_wrapped : ::fixy::FixedArray<bool, 2>{false, true}) {
            Program program{};
            const uint32_t iteration_ops = 8 + 6 + teacher_calls * NUM_OPS;
            for (uint32_t step = 0; step < 16; ++step) {
                program.vigil.mark_iteration_entry(program.context());
                if (is_student_wrapped)
                    program.vigil.mark_forward_entry(program.context(), IterationDetector::ModelNumber{1});
                program.run_loss(2);
                program.run_loss(6);
                for (uint32_t call = 0; call < teacher_calls; ++call)
                    (void)program.run_forward();
                program.run_loss(6);
                const uint32_t ops = program.region_ops();
                CRUCIBLE_TEST_ASSERT(kTest, ops == 0 || ops == iteration_ops);
            }
            CRUCIBLE_TEST_ASSERT(kTest, program.region_ops() == iteration_ops && program.vigil.is_compiled());
            CRUCIBLE_TEST_ASSERT(kTest, program.vigil.compiled_iterations() >= 8);
            uint32_t compiled = 0;
            for (uint32_t call = 0; call < 100; ++call) {
                compiled = program.run_forward();
                (void)program.run_other_ops(2);
            }
            CRUCIBLE_TEST_ASSERT(kTest, program.region_ops() == NUM_OPS && compiled == NUM_OPS);
            CRUCIBLE_TEST_ASSERT(kTest, program.has_region(0) && program.vigil.is_between_forwards());

            // After the mark of a step, the next forward of the teacher belongs
            // to an iteration, so it replays no region of its own.
            program.vigil.mark_iteration_entry(program.context());
            CRUCIBLE_TEST_ASSERT(kTest, !program.has_region(0) && !program.vigil.is_between_forwards());
        }
    }
    ::fixy::check::pass(kTest, "  test_a_teacher_leaves_its_iteration_whole: PASSED\n");
}

// Two branches of one forward take turns after each got a region of more than
// 1,024 slots.  The first op of the other branch leaves the region in the
// middle, the Vigil finds the region of that branch in the cache, and each op of
// the forward replays.
void test_a_branch_switches_to_a_region_of_many_slots() {
    Program program{};
    for (const Branch branch : ::fixy::FixedArray<Branch, 2>{Branch::First, Branch::Second}) {
        uint32_t compiled = 0;
        for (uint32_t call = 0; call < 8; ++call)
            compiled = program.run_branch(branch);
        CRUCIBLE_TEST_ASSERT(kTest, compiled == 2 * BRANCH_OPS && program.region_ops() == 2 * BRANCH_OPS);
        CRUCIBLE_TEST_ASSERT(kTest, program.region_slots() > 1024);
    }
    for (uint32_t turn = 0; turn < 4; ++turn) {
        CRUCIBLE_TEST_ASSERT(kTest, program.run_branch(Branch::First) == 2 * BRANCH_OPS);
        CRUCIBLE_TEST_ASSERT(kTest, program.run_branch(Branch::Second) == 2 * BRANCH_OPS);
    }
    ::fixy::check::pass(kTest, "  test_a_branch_switches_to_a_region_of_many_slots: PASSED\n");
}

// A program runs a loop with no mark before its first forward, such as one that fills
// the weights of its layers.  The loop replays its region, and it can end at each op.
// The first forward ends that region with no divergence, and it is recorded in full,
// so the third one replays.  The same holds when the region comes after the loop, or
// in the middle of the first forward.
void test_a_loop_before_the_first_forward_gives_way() {
    for (const uint32_t last_ops : ::fixy::FixedArray<uint32_t, 4>{0u, 1u, 3u, LOOP_OPS - 1}) {
        Program program{};
        (void)program.run_loop(LOOP_REPORT_OPS);
        crucible::test::flush_and_wait_region_published(kTest, program.vigil);
        (void)program.run_loop(LOOP_REST_OPS);
        CRUCIBLE_TEST_ASSERT(kTest, program.run_loop(3 * LOOP_OPS) > LOOP_OPS && program.region_ops() == LOOP_OPS);
        CRUCIBLE_TEST_ASSERT(kTest, program.run_loop(last_ops) == last_ops && program.vigil.is_compiled());
        CRUCIBLE_TEST_ASSERT(kTest, program.run_model(0, 1, NUM_OPS) == 0);
        CRUCIBLE_TEST_ASSERT(kTest, program.run_model(0, 1, NUM_OPS) == 0);
        CRUCIBLE_TEST_ASSERT(kTest, program.run_model(0, 1, NUM_OPS) == NUM_OPS);
        CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0);
    }
    for (const bool comes_in_the_forward : ::fixy::FixedArray<bool, 2>{false, true}) {
        Program program{};
        (void)program.run_loop(LOOP_REPORT_OPS, comes_in_the_forward ? Flush::No : Flush::Yes);
        if (!comes_in_the_forward) crucible::test::flush_and_wait_region_published(kTest, program.vigil);
        (void)program.run_model(0, 1, NUM_OPS, comes_in_the_forward ? Flush::AfterFirstOp : Flush::Yes);
        (void)program.run_model(0, 1, NUM_OPS);
        CRUCIBLE_TEST_ASSERT(kTest, program.run_model(0, 1, NUM_OPS) == NUM_OPS);
        CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0);
    }
    ::fixy::check::pass(kTest, "  test_a_loop_before_the_first_forward_gives_way: PASSED\n");
}

// The first forward of a model starts no region of a model that ended, although its
// ops are the same.  A rollback gives that region for the next ops, so the first
// forward after it replays.
void test_only_a_region_of_the_caller_starts_a_first_forward() {
    for (const bool rolls_back : ::fixy::FixedArray<bool, 2>{false, true}) {
        Program program{};
        for (uint32_t call = 0; call < 4; ++call)
            (void)program.run_model(0, 1, NUM_OPS);
        for (uint32_t call = 0; call < 4; ++call)
            (void)program.run_model(1, 2, NUM_OPS - 1);
        CRUCIBLE_TEST_ASSERT(kTest, program.region_ops() == NUM_OPS - 1);
        program.vigil.forget_model(program.context(), IterationDetector::ModelNumber{0});
        while (rolls_back && program.region_ops() != NUM_OPS)
            CRUCIBLE_TEST_ASSERT(kTest, program.vigil.rollback());
        CRUCIBLE_TEST_ASSERT(kTest, program.run_model(2, 1, NUM_OPS) == (rolls_back ? NUM_OPS : 0u));
        CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0);
    }
    ::fixy::check::pass(kTest, "  test_only_a_region_of_the_caller_starts_a_first_forward: PASSED\n");
}

// A pause keeps the storage of each external slot, which the front end reads
// after a forward to build a plan of it.  Then the eager word of the front end
// changes between two forwards.  The paused region was cut under the old word,
// so it does not go on, and the forwards record a region under the new word.
void test_a_change_of_the_eager_word_ends_a_pause() {
    Program program{};
    for (uint32_t call = 0; call < 5; ++call)
        (void)program.run_forward();
    (void)program.run_other_ops(2);
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.is_compiled() && program.has_external_storage());
    program.vigil.observe_eager_numerics(
        program.context(), EagerNumerics{}.with<crucible::eager::OneDnnMatmul>(crucible::EagerPrecision::BF16));
    CRUCIBLE_TEST_ASSERT(kTest, !program.vigil.is_compiled() && !program.has_external_storage());
    CRUCIBLE_TEST_ASSERT(kTest, program.run_forward() == 0);
    uint32_t compiled = 0;
    for (uint32_t call = 0; call < 5; ++call)
        compiled = program.run_forward();
    CRUCIBLE_TEST_ASSERT(kTest, compiled == NUM_OPS);
    ::fixy::check::pass(kTest, "  test_a_change_of_the_eager_word_ends_a_pause: PASSED\n");
}

}  // namespace test_vigil_dispatch
