// Random programs that record faster than the pipeline of their Vigil.
//
// Each run makes one or two Vigils on one thread, with a random size of the log and a random longest pause.  The
// program runs marked forwards or marked steps, empty forwards, flushes, forks, rollbacks and forwards that raise.
// The test then compares the ops that the program gave with the ops that the recording has, and the iterations
// that it ran with the ones that the pipeline found.  Each region must hold the ops of one whole iteration.
//
// The runs depend on the speed of the threads, but no assertion does: each one is true at any speed.  The flag
// --scale=K gives K times as many runs, and --seed=S gives other programs (fixy/check/Property.h).  So ctest runs a
// few programs, and `loop evidence run search` runs many.

#include <crucible/IterationDetector.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/RecordPauses.h>
#include <crucible/ScalarTail.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Effect.h>

#include "property_main.h"
#include "test_harness.h"
#include "vigil_harness.h"

#include <cstdint>
#include <utility>

namespace {

namespace fp = ::fixy::process;
using crucible::ForwardExit;
using crucible::IterationDetector;
using crucible::MetaLog;
using crucible::RecordPauses;
using crucible::RegionNode;
using crucible::ScalarTail;
using crucible::TensorMeta;
using crucible::TraceRing;
using crucible::Vigil;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr fp::WaitLimit kLimit{std::uint32_t{60000}};
constexpr uint32_t kModels = 3;
// A program starts no step after so many ops.  So one large model does not decide the time of the test, and a model of
// the most ops still gets four steps: the recording of its region and the replay of it.
constexpr uint64_t kMostStepOps = 200000;
// A pause that lasts this time lost its wake.
constexpr uint64_t kLongestPause = uint64_t{60} * 1000000000;
constexpr uint64_t kNever = ~uint64_t{0};

[[nodiscard]] uint64_t mix(uint64_t value) noexcept {
    value ^= value >> 30;
    value = ::fixy::wrapping_mul(value, uint64_t{0xBF58476D1CE4E5B9});
    value ^= value >> 27;
    value = ::fixy::wrapping_mul(value, uint64_t{0x94D049BB133111EB});
    return value ^ (value >> 31);
}

// The choices of one run, from the one word that the property draws.
struct Random final {
    uint64_t state = 1;
    [[nodiscard]] uint64_t below(uint64_t bound) noexcept {
        state = ::fixy::wrapping_add(state, uint64_t{0x9E3779B97F4A7C15});
        return mix(state) % bound;
    }
    [[nodiscard]] bool happens(uint64_t one_in) noexcept { return below(one_in) == 0; }
};

// A drawn number, whose bound is a count of 32 bits.
[[nodiscard]] uint32_t word_of(uint64_t drawn) noexcept {
    return ::fixy::narrow<uint32_t>(drawn).expect("the bound of the draw is a count of 32 bits");
}

// One iteration of a model, which is the same at each run.
struct Model final {
    uint64_t key = 0;
    uint32_t ops = 0;
    // One op in so many has records, and one in so many has a tail.
    uint32_t records_one_in = 1;
    uint32_t most_records = 1;
    uint32_t tail_one_in = 0;

    [[nodiscard]] uint64_t hash_at(uint32_t place) const noexcept { return mix(key + place); }
    [[nodiscard]] crucible::SchemaHash schema_at(uint32_t place) const noexcept {
        return crucible::SchemaHash{hash_at(place) | 1};
    }
    [[nodiscard]] uint32_t records_at(uint32_t place) const noexcept {
        const uint64_t hash = hash_at(place);
        return hash % records_one_in == 0 ? word_of((hash >> 20) % (most_records + 1)) : 0;
    }
    [[nodiscard]] bool has_tail_at(uint32_t place) const noexcept {
        return tail_one_in != 0 && (hash_at(place) >> 40) % tail_one_in == 0;
    }
};

using MostRecords = ::fixy::FixedArray<TensorMeta, crucible::kMostLiveRecords>;

[[nodiscard]] TensorMeta meta_of(uint64_t size) noexcept {
    const ::fixy::FixedArray<crucible::TensorDim, 1> sizes{
        crucible::tensor_dim(static_cast<int64_t>(size % 1000003) + 1)};
    TensorMeta meta{};
    meta.set_shape(crucible::contiguous_tensor_shape(crucible::TensorSizes{sizes.view()}).expect("a shape of rank 1"));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.layout = crucible::Layout::Strided;
    return meta;
}

// How an op reaches the Vigil: the record alone, or the dispatch, which can replay a region.
enum class Door : uint8_t {
    record,
    dispatch,
};

// Gives the op at the place of a model to the Vigil.  The size of each record tells its op, so a record that the
// program wrote over before its copy shows in the region.
void give_op(Vigil& vigil, Model const& model, uint32_t place, MostRecords& records, Door door) {
    const uint32_t count = model.records_at(place);
    TensorMeta meta = meta_of(model.hash_at(place));
    if (door == Door::dispatch)
        meta.data_ptr = crucible::mint_synthetic_data_ptr(
            crucible::SyntheticAddress{0x10000000 + uint64_t{place % 4096} * 0x1000000});
    for (uint32_t at = 0; at < count; ++at)
        records.set(::fixy::Index<crucible::kMostLiveRecords>::check(at).expect("a place of a record"), meta);
    TraceRing::Entry entry{};
    entry.schema_hash = model.schema_at(place);
    entry.shape_hash = crucible::ShapeHash{mix(model.hash_at(place) + 1) | 1};
    entry.num_inputs =
        ::fixy::narrow<uint16_t>(::fixy::min(count, crucible::kMostLiveRecords / 2)).expect("a count of inputs");
    entry.num_outputs = ::fixy::narrow<uint16_t>(count - entry.num_inputs).expect("a count of outputs");
    if (model.has_tail_at(place)) {
        ScalarTail tail{};
        CRUCIBLE_TEST_ASSERT(
            kTest, tail.try_append(static_cast<int64_t>(model.hash_at(place) >> 1), 5, crucible::ScalarType2::INT));
        vigil.op_record_stack(vigil.mint_producer_context()).give_live_tail(tail);
    }
    static_cast<void>(vigil.take_entry_marks(vigil.mint_producer_context()));
    if (door == Door::record)
        static_cast<void>(crucible::test::record_synthetic(vigil, entry, records, count));
    else
        static_cast<void>(crucible::test::dispatch_synthetic(vigil, entry, records, count));
}

struct Plan final {
    Vigil::Config config{};
    ::fixy::FixedArray<Model, kModels> models{};
    bool can_pause = true;
};

[[nodiscard]] Plan make_plan(Random& random, uint32_t least_ops) {
    Plan plan{};
    plan.can_pause = !random.happens(4);
    plan.config.longest_pause = RecordPauses::Time{plan.can_pause ? kLongestPause : uint64_t{0}};
    if (!random.happens(3)) plan.config.meta_log_budget = ::fixy::ByteCount{MetaLog::MIN_CAPACITY * sizeof(TensorMeta)};
    for (const auto at : plan.models.indices()) {
        constexpr ::fixy::FixedArray<uint64_t, 4> kSizes{8, 300, 5000, 60000};
        const uint64_t most = kSizes.at(::fixy::Index<4>::check(random.below(4)).expect("a size"));
        plan.models.set(
            at, Model{.key = random.below(kNever),
                      .ops = least_ops + word_of(random.below(most)),
                      .records_one_in = word_of(1 + random.below(6)),
                      .most_records = word_of(random.happens(3) ? crucible::kMostLiveRecords : 1 + random.below(6)),
                      .tail_one_in = word_of(random.happens(2) ? 0 : 1 + random.below(4))});
    }
    return plan;
}

// A Vigil with what its program did.
struct Session final {
    Vigil vigil;
    ::fixy::FixedArray<Model, kModels> models{};
    ::fixy::FixedArray<bool, kModels> ran{};
    bool can_pause = true;
    // The recording starts in the middle of a step after a divergence or a rollback, so a region can
    // then hold the end of a step.
    bool has_rolled_back = false;
    uint64_t given_ops = 0;
    uint64_t iterations = 0;
    uint64_t left_out = 0;
};

[[nodiscard]] Session start_session(Plan plan) {
    return Session{.vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()},
                                                 std::move(plan.config)),
                   .models = plan.models,
                   .can_pause = plan.can_pause};
}

[[nodiscard]] uint64_t count_lost_ops(Vigil const& vigil) {
    const Vigil::MetaLogFigures figures = vigil.meta_log_figures();
    return vigil.ring_drops() + figures.refused_ops + figures.refused_tails;
}

// A program that can pause loses nothing, and no pause reaches its limit.  A pause whose wake is lost sleeps for its
// whole time and can find its room then, so it does not count as one that reached its limit.  Its time shows it.
void check_losses(Session const& session) {
    const RecordPauses::Figures pauses = session.vigil.record_pauses();
    CRUCIBLE_TEST_ASSERT(kTest, pauses.left_out == session.left_out);
    CRUCIBLE_TEST_ASSERT(kTest, session.can_pause ? pauses.left_out == 0 : pauses.count == 0);
    if (!session.can_pause) return;
    CRUCIBLE_TEST_ASSERT(kTest, count_lost_ops(session.vigil) == 0 && pauses.limited == 0);
    CRUCIBLE_TEST_ASSERT(kTest, pauses.longest.raw() < kLongestPause);
    CRUCIBLE_TEST_ASSERT(kTest, session.vigil.lost_forwards() == 0);
}

// In a child of a fork no stage runs.  The recording goes on, nothing waits, and full buffers count each lost op.
void run_in_a_child(Session& session, Model const& model) {
    const auto run = [&session, &model]() noexcept {
        MostRecords records{};
        const uint64_t pauses = session.vigil.record_pauses().count;
        for (uint32_t op = 0; op < TraceRing::CAPACITY + 4096; ++op)
            give_op(session.vigil, model, op % model.ops, records, Door::record);
        CRUCIBLE_TEST_ASSERT(kTest, count_lost_ops(session.vigil) != 0);
        CRUCIBLE_TEST_ASSERT(kTest, session.vigil.record_pauses().count == pauses);
    };
    fp::ChildReport const report =
        fp::wait_within(fp::spawn_child(kTest, run).expect("the test starts a child"), kLimit)
            .expect("the test waits for its child");
    if (!report.is_exit_with(0)) ::fixy::report(::fixy::Sink::Err, "the child wrote:\n{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(kTest, !report.is_ended_at_limit() && report.is_exit_with(0));
}

// True when the region holds the ops of the model, with their records and their tails.
[[nodiscard]] bool holds_model(RegionNode const& region, Model const& model) noexcept {
    if (region.num_ops() != model.ops) return false;
    for (uint32_t place = 0; place < model.ops; ++place) {
        const auto& op = region.op_at(place);
        if (op.schema_hash != model.schema_at(place)) return false;
        if (op.input_metas().size() + op.output_metas().size() != model.records_at(place)) return false;
        if ((op.scalar_tail().size() != 0) != model.has_tail_at(place)) return false;
        const TensorMeta expected = meta_of(model.hash_at(place));
        for (TensorMeta const& meta : op.input_metas())
            if (meta.sizes != expected.sizes) return false;
        for (TensorMeta const& meta : op.output_metas())
            if (meta.sizes != expected.sizes) return false;
    }
    return true;
}

void check_active_region(Session& session) {
    if (session.vigil.diverged_count() != 0 || session.has_rolled_back) return;
    const bool is_right = session.vigil
                              .with_active_region(session.vigil.mint_producer_context(),
                                                  [&models = session.models](RegionNode const& region) noexcept {
                                                      for (Model const& model : models)
                                                          if (holds_model(region, model)) return true;
                                                      return false;
                                                  })
                              .value_or(true);
    CRUCIBLE_TEST_ASSERT(kTest, is_right && "a region holds the ops of no whole iteration");
}

// The events in the middle of an iteration, each at a random op or never.
struct Events final {
    uint64_t flush_at = kNever;
    uint64_t rollback_at = kNever;
    uint64_t fork_at = kNever;

    [[nodiscard]] static Events draw(Random& random, uint32_t ops) noexcept {
        return Events{.flush_at = random.happens(5) ? random.below(ops) : kNever,
                      .rollback_at = random.happens(9) ? random.below(ops) : kNever,
                      .fork_at = random.happens(60) ? random.below(ops) : kNever};
    }
};

// A forward of a random model.  Some of them raise in the middle.
void run_forward(Session& session, Random& random, MostRecords& records) {
    const auto at = ::fixy::Index<kModels>::check(random.below(kModels)).expect("a model");
    const Model model = session.models.at(at);
    const IterationDetector::ModelNumber number{::fixy::narrow<uint8_t>(at.raw()).expect("a number of a model")};
    const bool raises = random.happens(12);
    const uint32_t ops = raises ? word_of(random.below(uint64_t{model.ops} + 1)) : model.ops;
    const Events events = Events::draw(random, model.ops);
    Vigil& vigil = session.vigil;
    const uint64_t lost_before = count_lost_ops(vigil);

    vigil.mark_forward_entry(vigil.mint_producer_context(), number);
    const bool is_taken = vigil.can_hold_ops();
    for (uint32_t place = 0; is_taken && place < ops; ++place) {
        give_op(vigil, model, place, records, Door::record);
        ++session.given_ops;
        if (place == events.flush_at) CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
        if (place == events.fork_at) run_in_a_child(session, model);
    }
    vigil.mark_forward_exit(vigil.mint_producer_context(), number,
                            raises ? ForwardExit::raised : ForwardExit::returned);

    if (!is_taken) {
        ++session.left_out;
        CRUCIBLE_TEST_ASSERT(kTest, vigil.has_forward_with_refused_ops());
        return;
    }
    // The second whole forward of a model is an iteration, and each later one.
    const bool is_whole = !raises && count_lost_ops(vigil) == lost_before;
    if (is_whole && session.ran.exchange(at, true)) ++session.iterations;
}

// Forwards with no recorded op, such as the ones that a compiled region replays.
void run_empty_forwards(Session& session, uint64_t forwards) {
    constexpr IterationDetector::ModelNumber kEmpty{9};
    for (uint64_t forward = 0; forward < forwards; ++forward) {
        session.vigil.mark_forward_entry(session.vigil.mint_producer_context(), kEmpty);
        if (!session.vigil.can_hold_ops()) ++session.left_out;
        session.vigil.mark_forward_exit(session.vigil.mint_producer_context(), kEmpty, ForwardExit::returned);
    }
}

[[nodiscard]] bool run_forwards(uint64_t word) {
    Random random{.state = mix(word)};
    MostRecords records{};
    Session session = start_session(make_plan(random, 1));
    const uint64_t forwards = 4 + random.below(12);
    for (uint64_t forward = 0; forward < forwards; ++forward) {
        run_forward(session, random, records);
        CRUCIBLE_TEST_ASSERT(kTest,
                             session.vigil.ring_total_produced() + count_lost_ops(session.vigil) == session.given_ops);
        if (random.happens(4)) run_empty_forwards(session, random.below(6000));
        if (random.happens(10)) check_active_region(session);
        check_losses(session);
    }
    // The flush covers the exit of the last forward.
    CRUCIBLE_TEST_ASSERT(kTest, session.vigil.flush(kTest).is_ok());
    check_losses(session);
    check_active_region(session);
    // A gap can also end a whole forward beside it (TraceRing::GAP_BLOCK_OPS).
    const uint64_t found = session.vigil.bg_iterations_completed();
    CRUCIBLE_TEST_ASSERT(kTest, found <= session.iterations);
    if (count_lost_ops(session.vigil) == 0 && session.vigil.lost_forwards() == 0)
        CRUCIBLE_TEST_ASSERT(kTest, found == session.iterations);
    return true;
}

// One iteration of a loop with step marks.  Its ops go through the dispatch, so a region can replay them.
void run_step(Session& session, Random& random, MostRecords& records) {
    const uint64_t number = random.happens(8) ? random.below(kModels) : 0;
    const Model model = session.models.at(::fixy::Index<kModels>::check(number).expect("a model"));
    const Events events = Events::draw(random, model.ops);
    Vigil& vigil = session.vigil;
    vigil.mark_iteration_entry(vigil.mint_producer_context());
    if (!vigil.can_hold_ops()) {
        ++session.left_out;
        return;
    }
    for (uint32_t place = 0; place < model.ops; ++place) {
        give_op(vigil, model, place, records, Door::dispatch);
        ++session.given_ops;
        if (place == events.flush_at) CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
        if (place == events.rollback_at) {
            static_cast<void>(vigil.rollback());
            session.has_rolled_back = true;
        }
        if (place == events.fork_at) run_in_a_child(session, model);
    }
}

// Two sessions take turns on one thread.
[[nodiscard]] bool run_steps(uint64_t word) {
    // A region of a loop of a few ops holds two turns of it.
    constexpr uint32_t kLeastOps = 40;
    Random random{.state = mix(word)};
    MostRecords records{};
    Session first = start_session(make_plan(random, kLeastOps));
    Session second = start_session(make_plan(random, kLeastOps));
    const uint64_t steps = 4 + random.below(8);
    for (uint64_t step = 0; step < steps && first.given_ops + second.given_ops < kMostStepOps; ++step) {
        Session& session = random.happens(4) ? second : first;
        run_step(session, random, records);
        check_losses(session);
        if (random.happens(6)) check_active_region(session);
    }
    const auto check_end = [](Session& session) {
        CRUCIBLE_TEST_ASSERT(kTest, session.vigil.flush(kTest).is_ok());
        check_losses(session);
        check_active_region(session);
    };
    check_end(first);
    check_end(second);
    return true;
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    using ::fixy::check::Draw;
    using ::fixy::check::RunCount;
    ::fixy::check::property(test, plan, "a program of forwards loses nothing that it does not count", RunCount{3},
                            [](Draw& draw) noexcept { return run_forwards(draw.word()); });
    ::fixy::check::property(test, plan, "a program of steps loses nothing that it does not count", RunCount{2},
                            [](Draw& draw) noexcept { return run_steps(draw.word()); });
    return 0;
}
