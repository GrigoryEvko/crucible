// End-to-end tests drive the detector, but only along its ordinary path.
// What needs direct coverage is where a signature match and an iteration
// boundary disagree: a signature that occurs more than once per iteration,
// a body built from repeated layers, a run of equal groups inside one
// iteration, a period that stops holding, and the refuted period that must
// survive a restart.

#include <crucible/IterationDetector.h>
#include <crucible/IterationDetectorState.h>
#include <fixy/ScopedView.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using crucible::IterationDetector;
using crucible::SchemaHash;
using crucible::ShapeHash;

namespace {

constexpr uint32_t K = IterationDetector::K;

// The allocation capability of each detector of the test.
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

SchemaHash H(uint64_t v) { return SchemaHash{v}; }

// The ops at which a test of a divergence leaves the region of a period.  A
// test with one event, or with one event that repeats, diverges at the first.
constexpr IterationDetector::OpKey kDivergentOp = IterationDetector::OpKey::of(SchemaHash{0xD0}, ShapeHash{});
constexpr IterationDetector::OpKey kOtherDivergentOp = IterationDetector::OpKey::of(SchemaHash{0xD1}, ShapeHash{});

struct Op {
    uint64_t schema = 0;
    uint64_t shape = 0;
};

// Every boundary the detector reports over a stream, as the absolute op
// index at which check() returned true, the length it reported and its
// source.
struct Boundary {
    uint64_t op_index = 0;
    uint32_t length = 0;
    IterationDetector::BoundarySource source = IterationDetector::BoundarySource::periodicity;
};

using MarkKind = IterationDetector::MarkKind;
using BoundarySource = IterationDetector::BoundarySource;

// The boundaries of one feed.  The longest stream of the test has 2688 ops,
// and each period has K ops or more, so a feed reports at most 538.
inline constexpr std::size_t kBoundaryCapacity = 1024;
using Boundaries = ::fixy::FixedList<Boundary, kBoundaryCapacity>;

// The ops of the recorded MLP of inference_mlp_body.
inline constexpr std::size_t kMlpOps = 46;

// The count of the iterations of a body in a feed.
enum class Iterations : std::uint32_t {
};

// The absolute index of the first op of a feed in the stream of the detector.
enum class StreamOp : std::uint64_t {
};

// A position in a body, such as the first op of a feed or the first op of a
// window.
enum class BodyOffset : std::uint32_t {
};

// A period of a stream, as a count of ops.
enum class Period : std::uint32_t {
};

// The count of the last boundaries that assert_settles_on checks.
enum class TailCount : std::size_t {
};

// The op of the body at position, which wraps around the end of the body.
[[nodiscard]] Op op_at(::fixy::View<Op const> body, BodyOffset position) {
    return *body.get(std::to_underlying(position) % body.size()).expect("a position modulo the size is in the body");
}

// The boundaries of iterations copies of body, from the op of body at
// first_offset.  The first op of the stream has the index first_op_index.
[[nodiscard]] Boundaries feed(IterationDetector& detector, ::fixy::View<Op const> body, Iterations iterations,
                              StreamOp first_op_index = StreamOp{0}, BodyOffset first_offset = BodyOffset{0}) {
    Boundaries boundaries{};
    uint64_t op_index = std::to_underlying(first_op_index);
    const uint64_t total = uint64_t{std::to_underlying(iterations)} * body.size();
    for (uint64_t n = 0; n < total; ++n, ++op_index) {
        const Op op = *body.get((std::to_underlying(first_offset) + n) % body.size())
                           .expect("a position modulo the size is in the body");
        if (detector.check(kAlloc, SchemaHash{op.schema}, ShapeHash{op.shape}))
            static_cast<void>(
                boundaries.append(Boundary{op_index, detector.last_completed_len, detector.boundary_source()})
                    .expect("the boundaries of one feed fit kBoundaryCapacity"));
    }
    return boundaries;
}

// The boundary at position of a feed.
[[nodiscard]] Boundary boundary_at(Boundaries const& boundaries, std::size_t position) {
    return *boundaries.get(position).expect("the feed reported the boundary");
}

// The smallest period of the stream body^infinity that is K or more: the
// smallest multiple of the primitive period of the body. O(L^2).
[[nodiscard]] Period expected_period(::fixy::View<Op const> body) {
    const auto length = static_cast<uint32_t>(body.size());
    uint32_t primitive = length;
    for (uint32_t divisor = 1; divisor < length; ++divisor) {
        if (length % divisor != 0) continue;
        bool is_period = true;
        for (uint32_t i = 0; i < length && is_period; ++i) {
            const Op here = op_at(body, BodyOffset{i});
            const Op there = op_at(body, BodyOffset{i + divisor});
            is_period = here.schema == there.schema && here.shape == there.shape;
        }
        if (is_period) {
            primitive = divisor;
            break;
        }
    }
    uint32_t period = primitive;
    while (period < K)
        period += primitive;
    return Period{period};
}

// How many of the body's circular K-op windows equal the one at phase. O(L*K).
[[nodiscard]] uint32_t window_count(::fixy::View<Op const> body, BodyOffset phase) {
    const auto length = static_cast<uint32_t>(body.size());
    uint32_t count = 0;
    for (uint32_t other = 0; other < length; ++other) {
        bool same = true;
        for (uint32_t i = 0; i < K && same; ++i) {
            const Op a = op_at(body, BodyOffset{std::to_underlying(phase) + i});
            const Op b = op_at(body, BodyOffset{other + i});
            same = a.schema == b.schema && a.shape == b.shape;
        }
        count += same ? 1u : 0u;
    }
    return count;
}

// Checks that a stream settles on its true period: the tail of the report is
// all one length, that length is the true period, and consecutive reports are
// exactly one period apart.
void assert_settles_on(Boundaries const& boundaries, Period period, TailCount tail) {
    CRUCIBLE_TEST_ASSERT(kTest, boundaries.size() > std::to_underlying(tail));
    for (size_t i = boundaries.size() - std::to_underlying(tail); i < boundaries.size(); ++i) {
        CRUCIBLE_TEST_ASSERT(kTest, boundary_at(boundaries, i).length == std::to_underlying(period));
        CRUCIBLE_TEST_ASSERT(kTest, boundary_at(boundaries, i).op_index - boundary_at(boundaries, i - 1).op_index
                                        == std::to_underlying(period));
    }
}

uint64_t next_random(uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

// The ops PyTorch records for one no_grad forward of Linear(128,128)+ReLU x3
// then Linear(128,10), as the recording shows them: aten::linear records ten
// nested ops in post-order, ReLU records two. Schema and shape hashes are the
// recorded ones. Layers 0 to 2 are identical op for op, so the signature
// matches at every layer and any two adjacent layers form a square.
[[nodiscard]] ::fixy::FixedList<Op, kMlpOps> inference_mlp_body() {
    constexpr uint64_t AS_STRIDED = 0xd5788a09ae51260bULL;
    constexpr uint64_t TRANSPOSE = 0xcf885c3f9f1760a9ULL;
    constexpr uint64_t T = 0x5c094a679434c76dULL;
    constexpr uint64_t EXPAND = 0x08b1975c9ab62e93ULL;
    constexpr uint64_t COPY = 0x2370b5ef15fdbe37ULL;
    constexpr uint64_t RESOLVE_CONJ = 0x6d1be48448f5b708ULL;
    constexpr uint64_t ADDMM = 0xc3aa7240d6723aacULL;
    constexpr uint64_t LINEAR = 0xbaac84e811a921f6ULL;
    constexpr uint64_t CLAMP_MIN = 0x7452edb687fccec9ULL;
    constexpr uint64_t RELU = 0x4e408bc8ab40f455ULL;

    const ::fixy::FixedArray<Op, 12> hidden = {
        Op{AS_STRIDED, 0xe8173d7fadd93585ULL},
        Op{TRANSPOSE, 0xe8173d7fadd93585ULL},
        Op{T, 0xe8173d7fadd93585ULL},
        Op{AS_STRIDED, 0xcffdb162079a442cULL},
        Op{EXPAND, 0xcffdb162079a442cULL},
        Op{COPY, 0x2441b799b8336b25ULL},
        Op{RESOLVE_CONJ, 0x48cf127885f01d25ULL},
        Op{RESOLVE_CONJ, 0x48cf127885f01d25ULL},
        Op{ADDMM, 0x1ec472dd81226a98ULL},
        Op{LINEAR, 0xf96bd5f4ed8bab4cULL},
        Op{CLAMP_MIN, 0x48cf127885f01d25ULL},
        Op{RELU, 0x48cf127885f01d25ULL},
    };
    const ::fixy::FixedArray<Op, 10> head = {
        Op{AS_STRIDED, 0x7ef93346e220078fULL},
        Op{TRANSPOSE, 0x7ef93346e220078fULL},
        Op{T, 0x7ef93346e220078fULL},
        Op{AS_STRIDED, 0x98b982a64e5976e6ULL},
        Op{EXPAND, 0x98b982a64e5976e6ULL},
        Op{COPY, 0xf67909131a9e601dULL},
        Op{RESOLVE_CONJ, 0x0137544d7ba3f1efULL},
        Op{RESOLVE_CONJ, 0x48cf127885f01d25ULL},
        Op{ADDMM, 0x79016729776b50c0ULL},
        Op{LINEAR, 0xd6d938c419a8e840ULL},
    };

    ::fixy::FixedList<Op, kMlpOps> body{};
    for (int layer = 0; layer < 3; ++layer) {
        for (const Op op : hidden)
            static_cast<void>(body.append(op).expect("the MLP has 46 ops"));
    }
    for (const Op op : head)
        static_cast<void>(body.append(op).expect("the MLP has 46 ops"));
    return body;
}

// The ops of one iteration of a loop of aten::_foreach_add over 12 tensors of
// one extent, then a relu of one output, as the CPU path records them.  Each
// tensor gives one group of six ops in post-order (empty_strided, copy_,
// _to_copy, to.dtype, add.Tensor, add.Scalar), so the iteration holds a run
// of 12 equal groups.  Then come _foreach_add, clamp_min and relu.
inline constexpr std::size_t kForeachTensors = 12;
inline constexpr std::size_t kForeachGroupOps = 6;
inline constexpr std::size_t kForeachOps = kForeachTensors * kForeachGroupOps + 3;

[[nodiscard]] ::fixy::FixedList<Op, kForeachOps> foreach_add_body() {
    ::fixy::FixedList<Op, kForeachOps> body{};
    for (std::size_t tensor = 0; tensor < kForeachTensors; ++tensor) {
        for (uint64_t member = 0; member < kForeachGroupOps; ++member)
            static_cast<void>(body.append(Op{0x610 + member, 0x16}).expect("the loop has 75 ops"));
    }
    for (uint64_t tail = 0; tail < 3; ++tail)
        static_cast<void>(body.append(Op{0x620 + tail, 0x16}).expect("the loop has 75 ops"));
    return body;
}

// The ops of one iteration of a loop of aten::_fused_adam_ over 10
// parameters.  The CPU kernel reads each step tensor of rank zero with
// item(), which runs _local_scalar_dense, so the iteration holds a run of
// ten equal pairs, then _fused_adam_ itself.
inline constexpr std::size_t kAdamParams = 10;
inline constexpr std::size_t kAdamOps = 2 * kAdamParams + 1;

[[nodiscard]] ::fixy::FixedList<Op, kAdamOps> fused_adam_body() {
    ::fixy::FixedList<Op, kAdamOps> body{};
    for (std::size_t param = 0; param < kAdamParams; ++param) {
        static_cast<void>(body.append(Op{0x710, 0x0}).expect("the loop has 21 ops"));
        static_cast<void>(body.append(Op{0x711, 0x0}).expect("the loop has 21 ops"));
    }
    static_cast<void>(body.append(Op{0x712, 0x8}).expect("the loop has 21 ops"));
    return body;
}

// The ops of one iteration with two runs of six equal groups of six ops, and
// a different tail of three ops after each run.  Each run holds a square of
// one group and of two groups.
inline constexpr std::size_t kRunGroups = 6;
inline constexpr std::size_t kTwoRunsOps = 2 * (kRunGroups * kForeachGroupOps + 3);

[[nodiscard]] ::fixy::FixedList<Op, kTwoRunsOps> two_runs_body() {
    ::fixy::FixedList<Op, kTwoRunsOps> body{};
    constexpr ::fixy::FixedArray<uint64_t, 2> kTails{0x820, 0x830};
    for (const uint64_t tail_schema : kTails) {
        for (std::size_t group = 0; group < kRunGroups; ++group) {
            for (uint64_t member = 0; member < kForeachGroupOps; ++member)
                static_cast<void>(body.append(Op{0x810 + member, 0x18}).expect("the loop has 78 ops"));
        }
        for (uint64_t tail = 0; tail < 3; ++tail)
            static_cast<void>(body.append(Op{tail_schema + tail, 0x18}).expect("the loop has 78 ops"));
    }
    return body;
}

[[nodiscard]] bool is_same_op(Op left, Op right) { return left.schema == right.schema && left.shape == right.shape; }

// When the foreground of the model takes a region that the detector published.
enum class Uptake : std::uint8_t {
    // At the op after the boundary that published the region.
    AtOnce,
    // At the first op of the next iteration of the loop.
    NextIteration,
};

// What the foreground of the model does with an op.
enum class ForegroundMode : std::uint8_t {
    Records,
    Aligns,
    Replays,
};

// The ops of a region of the model, and the ops that the detector received
// since its last restart.  The longest body of a model run has 75 ops, and a
// run feeds at most 40 iterations of it.
inline constexpr std::size_t kRegionCapacity = 128;
inline constexpr std::size_t kRecordedCapacity = 4096;
using RegionOps = ::fixy::FixedList<Op, kRegionCapacity>;

// The state of a model run at its end.
struct ForegroundRun {
    ForegroundMode mode = ForegroundMode::Records;
    // The length of the region that the foreground replays at the end, or
    // zero when it does not replay.
    std::size_t region_length = 0;
    uint32_t divergences = 0;
};

// Feeds iterations copies of body through a model of the foreground of the
// Vigil.  The foreground records each op into the detector.  A boundary
// publishes the iteration that it completed as a region, and the foreground
// takes it at uptake.  Then it aligns: it records nothing until the last K
// ops equal the first K ops of the region.  Then it replays: it records
// nothing while each op equals the next op of the region.  An op that does
// not is a divergence: the detector restarts with the key of that op, the op
// is not recorded, and the foreground records again from the next op.
// Complexity: O(ops * K), with O(P) for each published region.
[[nodiscard]] ForegroundRun run_with_foreground(IterationDetector& detector, ::fixy::View<Op const> body,
                                                Iterations iterations, Uptake uptake) {
    ForegroundRun run{};
    ::fixy::FixedList<Op, kRecordedCapacity> recorded{};
    RegionOps region{};
    RegionOps pending{};
    bool has_pending = false;
    uint64_t aligned_ops = 0;
    uint64_t cursor = 0;
    const uint64_t total = uint64_t{std::to_underlying(iterations)} * body.size();
    for (uint64_t n = 0; n < total; ++n) {
        const Op op = op_at(body, BodyOffset{static_cast<uint32_t>(n % body.size())});
        const bool starts_iteration = n % body.size() == 0;
        if (run.mode == ForegroundMode::Records && has_pending && (uptake == Uptake::AtOnce || starts_iteration)) {
            region.clear();
            for (const Op pending_op : pending)
                static_cast<void>(region.append(pending_op).expect("a region fits kRegionCapacity"));
            has_pending = false;
            aligned_ops = 0;
            run.mode = ForegroundMode::Aligns;
        }
        if (run.mode == ForegroundMode::Records) {
            static_cast<void>(recorded.append(op).expect("the ops since a restart fit kRecordedCapacity"));
            if (!detector.check(kAlloc, SchemaHash{op.schema}, ShapeHash{op.shape})) continue;
            const std::size_t length = detector.last_completed_len;
            const std::size_t first = recorded.size() - K - length;
            pending.clear();
            for (std::size_t offset = 0; offset < length; ++offset)
                static_cast<void>(
                    pending.append(op_at(recorded.view(), BodyOffset{static_cast<uint32_t>(first + offset)}))
                        .expect("a region fits kRegionCapacity"));
            has_pending = true;
            continue;
        }
        if (run.mode == ForegroundMode::Aligns) {
            ++aligned_ops;
            if (aligned_ops < K) continue;
            bool is_aligned = true;
            for (uint32_t i = 0; i < K && is_aligned; ++i)
                is_aligned = is_same_op(op_at(body, BodyOffset{static_cast<uint32_t>((n + 1 - K + i) % body.size())}),
                                        op_at(region.view(), BodyOffset{i}));
            if (!is_aligned) continue;
            run.mode = ForegroundMode::Replays;
            cursor = K;
            continue;
        }
        if (is_same_op(op, op_at(region.view(), BodyOffset{static_cast<uint32_t>(cursor % region.size())}))) {
            ++cursor;
            continue;
        }
        ++run.divergences;
        detector.restart_after_divergence(IterationDetector::OpKey::of(SchemaHash{op.schema}, ShapeHash{op.shape}));
        recorded.clear();
        has_pending = false;
        run.mode = ForegroundMode::Records;
    }
    run.region_length = run.mode == ForegroundMode::Replays ? region.size() : 0;
    return run;
}

void test_signature_build_requires_K_ops() {
    IterationDetector d;
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(1)));
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(2)));
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(3)));
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(4)));
    CRUCIBLE_TEST_ASSERT(kTest, d.signature_len.get() == 4);
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(5)));
    CRUCIBLE_TEST_ASSERT(kTest, d.signature_len.get() == 5);
    ::fixy::check::pass(kTest, "  test_signature_build:            PASSED\n");
}

void test_boundary_needs_two_equal_iterations() {
    IterationDetector d;
    const ::fixy::FixedArray<SchemaHash, 5> sig{H(100), H(200), H(300), H(400), H(500)};
    for (auto h : sig)
        CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, h));
    // One repeat is one iteration and nothing to compare it with.
    for (auto h : sig)
        CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, h));
    CRUCIBLE_TEST_ASSERT(kTest, !d.confirmed);
    CRUCIBLE_TEST_ASSERT(kTest, d.boundaries_detected.get() == 0);
    // The third copy completes the square. The boundary fires on its last op.
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, sig.at(::fixy::index<0>())));
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, sig.at(::fixy::index<1>())));
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, sig.at(::fixy::index<2>())));
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, sig.at(::fixy::index<3>())));
    CRUCIBLE_TEST_ASSERT(kTest, d.check(kAlloc, sig.at(::fixy::index<4>())));
    CRUCIBLE_TEST_ASSERT(kTest, d.confirmed);
    CRUCIBLE_TEST_ASSERT(kTest, d.last_completed_len == 5);
    CRUCIBLE_TEST_ASSERT(kTest, d.boundaries_detected.get() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, d.ops_since_boundary.get() == K);
    ::fixy::check::pass(kTest, "  test_boundary_two_iterations:    PASSED\n");
}

void test_unequal_iterations_do_not_fire() {
    // Three signature matches whose gaps differ. The old matcher reported a
    // boundary here, of whatever length the last gap had.
    IterationDetector d;
    const ::fixy::FixedArray<SchemaHash, 5> sig{H(1), H(2), H(3), H(4), H(5)};
    for (auto h : sig)
        CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, h));
    for (auto h : sig)
        CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, h));
    for (uint64_t i = 0; i < 10; i++)
        CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(1000 + i)));
    for (auto h : sig)
        CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, h));
    CRUCIBLE_TEST_ASSERT(kTest, d.boundaries_detected.get() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, !d.confirmed);
    ::fixy::check::pass(kTest, "  test_unequal_iterations:         PASSED\n");
}

void test_broken_period_is_refuted() {
    IterationDetector d;
    const ::fixy::FixedArray<Op, 5> body{Op{1, 0}, Op{2, 0}, Op{3, 0}, Op{4, 0}, Op{5, 0}};
    const Boundaries boundaries = feed(d, body.view(), Iterations{4});
    CRUCIBLE_TEST_ASSERT(kTest, boundaries.size() != 0);
    CRUCIBLE_TEST_ASSERT(kTest, d.confirmed);

    // The next iteration breaks after three ops.
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(1)));
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(2)));
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(3)));
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(999)));
    CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(1)));
    CRUCIBLE_TEST_ASSERT(kTest, !d.confirmed);
    CRUCIBLE_TEST_ASSERT(kTest, d.refuted_count_ == 1);
    ::fixy::check::pass(kTest, "  test_broken_period:              PASSED\n");
}

void test_sub_period_signature_mlp_aten_level() {
    // The eleven ATen ops of the inference MLP, schema only: t, addmm, relu
    // three times, then t, addmm. The signature t addmm relu t addmm matches
    // at offsets 0, 3 and 6 of every iteration. The old matcher reported
    // boundaries of 6 and 5 ops in turn, and every other replay diverged.
    ::fixy::FixedList<Op, 11> body{};
    for (int layer = 0; layer < 3; ++layer) {
        static_cast<void>(body.append(Op{1, 0}).expect("the body has 11 ops"));
        static_cast<void>(body.append(Op{2, 0}).expect("the body has 11 ops"));
        static_cast<void>(body.append(Op{3, 0}).expect("the body has 11 ops"));
    }
    static_cast<void>(body.append(Op{1, 0}).expect("the body has 11 ops"));
    static_cast<void>(body.append(Op{2, 0}).expect("the body has 11 ops"));

    IterationDetector d;
    const Boundaries boundaries = feed(d, body.view(), Iterations{40});
    CRUCIBLE_TEST_ASSERT(kTest, boundaries.size() != 0);
    for (const auto& boundary : boundaries)
        CRUCIBLE_TEST_ASSERT(kTest, boundary.length == 11);
    // The square is complete after two iterations. The first boundary then
    // waits for the earliest window that occurs once per iteration, t addmm
    // relu t addmm occurs three times, and 2 3 1 2 1 at offset 7 once.
    CRUCIBLE_TEST_ASSERT(kTest, boundary_at(boundaries, 0).op_index == 2 * 11 + 7 + K - 1);
    assert_settles_on(boundaries, Period{11}, TailCount{boundaries.size() - 1});
    ::fixy::check::pass(kTest, "  test_sub_period_aten_level:      PASSED\n");
}

void test_repeated_layers_recorded_mlp() {
    // The recorded stream. Layers 0 and 1 form a square of 12 ops, so the
    // detector may accept 12 first. Layer 3 breaks that period, the period is
    // refuted, and the detector settles on the 46-op iteration.
    const auto body = inference_mlp_body();
    CRUCIBLE_TEST_ASSERT(kTest, body.size() == 46);

    IterationDetector d;
    const Boundaries boundaries = feed(d, body.view(), Iterations{30});
    assert_settles_on(boundaries, Period{46}, TailCount{20});
    size_t wrong = 0;
    for (const auto& boundary : boundaries)
        wrong += boundary.length != 46 ? 1u : 0u;
    CRUCIBLE_TEST_ASSERT(kTest, wrong <= 2);

    // The iteration begins at a window that occurs once per period, so the
    // foreground cannot align at a hidden layer. Every such window touches
    // the head layer, and the earliest one starts four ops before it.
    CRUCIBLE_TEST_ASSERT(kTest, d.phase_is_unique);
    for (const Boundary& boundary : boundaries)
        CRUCIBLE_TEST_ASSERT(kTest, boundary.source == BoundarySource::periodicity);
    const uint64_t iteration_start = boundary_at(boundaries, boundaries.size() - 1).op_index + 1 - K;
    const auto phase = static_cast<uint32_t>(iteration_start % 46);
    CRUCIBLE_TEST_ASSERT(kTest, window_count(body.view(), BodyOffset{phase}) == 1);
    CRUCIBLE_TEST_ASSERT(kTest, phase == 32);
    ::fixy::check::pass(kTest, "  test_repeated_layers_mlp:        PASSED ({} early boundaries)\n", wrong);
}

// How the stream of a test of the mark gives the point of the mark to the
// detector.
enum class MarkTiming : std::uint8_t {
    // The point of the newest forward that started, at or before the op.
    Behind,
    // The point of the next forward, ahead of the op, as from a producer that
    // runs ahead of the detect stage.
    Ahead,
};

// The boundaries of iterations copies of body, with the mark of the entry of
// a forward at op 0 of each copy.  The detector reads the mark before each op,
// as the detect stage does.
[[nodiscard]] Boundaries feed_with_marks(IterationDetector& detector, ::fixy::View<Op const> body,
                                         Iterations iterations, MarkTiming timing) {
    Boundaries boundaries{};
    const uint64_t length = body.size();
    const uint64_t total = uint64_t{std::to_underlying(iterations)} * length;
    for (uint64_t op_index = 0; op_index < total; ++op_index) {
        const uint64_t started = op_index - op_index % length;
        detector.note_mark(MarkKind::forward_entry, op_index,
                           timing == MarkTiming::Behind ? started : started + length);
        const uint32_t position =
            ::fixy::narrow<uint32_t>(op_index % length).expect("a position in a body of 46 ops fits 32 bits");
        const Op op = op_at(body, BodyOffset{position});
        if (detector.check(kAlloc, SchemaHash{op.schema}, ShapeHash{op.shape}))
            static_cast<void>(
                boundaries.append(Boundary{op_index, detector.last_completed_len, detector.boundary_source()})
                    .expect("the boundaries of one feed fit kBoundaryCapacity"));
    }
    return boundaries;
}

// The recorded MLP with the mark of the entry of a forward on its first op.
// The ops of a nest come in post-order, so the first op of the forward is the
// as_strided at depth 2 that opens the span of the first linear, a nested op.
// The front end folds the mark into its guard word, which the shape stands for
// here.
[[nodiscard]] ::fixy::FixedList<Op, kMlpOps> marked_mlp_body() {
    const auto plain = inference_mlp_body();
    ::fixy::FixedList<Op, kMlpOps> marked{};
    bool is_first = true;
    for (const Op op : plain) {
        const Op kept = is_first ? Op{op.schema, op.shape ^ 0x8000000000000000ULL} : op;
        static_cast<void>(marked.append(kept).expect("the MLP has 46 ops"));
        is_first = false;
    }
    return marked;
}

// The marks of the entry of a forward cut the iterations: each boundary is at
// the first op of the forward, a nested op, and not at the rarest window of
// the head layer (phase 32 with no mark).  The periodicity search would first
// report layer squares of 12 ops, and the marks report none.  The mark folds
// into the key of the op, so its window occurs once in each period, and the
// foreground aligns at one place.  A mark ahead of the detector and a mark
// behind it give the same boundaries.
void test_forward_marks_cut_the_iterations() {
    const auto body = marked_mlp_body();
    const ::fixy::FixedArray<MarkTiming, 2> timings{MarkTiming::Behind, MarkTiming::Ahead};
    for (const MarkTiming timing : timings) {
        IterationDetector d;
        const Boundaries boundaries = feed_with_marks(d, body.view(), Iterations{30}, timing);
        assert_settles_on(boundaries, Period{46}, TailCount{boundaries.size() - 1});
        CRUCIBLE_TEST_ASSERT(kTest, d.phase_is_unique);
        for (const Boundary& boundary : boundaries) {
            CRUCIBLE_TEST_ASSERT(kTest, boundary.length == 46 && boundary.source == BoundarySource::forward_mark);
            CRUCIBLE_TEST_ASSERT(kTest, (boundary.op_index + 1 - K) % 46 == 0);
        }
    }
    ::fixy::check::pass(kTest, "  test_forward_marks_cut:          PASSED\n");
}

// A mark whose key the front end did not fold has the window of each hidden
// layer, which repeats in the period.  Its kind names no phase, the
// periodicity search takes the boundaries, and the rule of the rarest window
// holds, so the foreground cannot align at a hidden layer.
void test_a_mark_with_a_repeated_window_names_no_phase() {
    const auto body = inference_mlp_body();
    IterationDetector d;
    const Boundaries boundaries = feed_with_marks(d, body.view(), Iterations{30}, MarkTiming::Behind);
    assert_settles_on(boundaries, Period{46}, TailCount{20});
    CRUCIBLE_TEST_ASSERT(kTest, d.phase_is_unique);
    CRUCIBLE_TEST_ASSERT(kTest, d.source() == BoundarySource::periodicity);
    CRUCIBLE_TEST_ASSERT(kTest, boundary_at(boundaries, boundaries.size() - 1).source == BoundarySource::periodicity);
    const uint64_t iteration_start = boundary_at(boundaries, boundaries.size() - 1).op_index + 1 - K;
    CRUCIBLE_TEST_ASSERT(kTest, iteration_start % 46 == 32);
    ::fixy::check::pass(kTest, "  test_mark_with_repeated_window:  PASSED\n");
}

// The bits that stand for the marks in the guard word of the first op after
// a mark: the front end folds each mark into the key of its op.
constexpr uint64_t kForwardBit = 0x8000000000000000ULL;
constexpr uint64_t kIterationBit = 0x4000000000000000ULL;

// A mark of one kind at one position of each copy of a body.
struct BodyMark {
    MarkKind kind = MarkKind::forward_entry;
    uint32_t offset = 0;
};

// Whether a feed of marks gives its marks to the detector.
enum class Marking : std::uint8_t {
    Given,
    Withheld,
};

// The boundaries of iterations copies of body from the op at first_offset,
// with the marks of the body.  A mark comes before its op, as the detect stage
// gives it.  The first op of the feed has the index first_op_index.
// Complexity: O(ops * marks).
[[nodiscard]] Boundaries feed_marked(IterationDetector& detector, ::fixy::View<Op const> body,
                                     ::fixy::View<BodyMark const> marks, Iterations iterations,
                                     Marking marking = Marking::Given, BodyOffset first_offset = BodyOffset{0}) {
    Boundaries boundaries{};
    const uint64_t length = body.size();
    const uint64_t total = uint64_t{std::to_underlying(iterations)} * length;
    for (uint64_t op_index = 0; op_index < total; ++op_index) {
        const uint64_t position = (std::to_underlying(first_offset) + op_index) % length;
        for (const BodyMark& mark : marks) {
            if (marking == Marking::Given && mark.offset == position) detector.note_mark(mark.kind, op_index, op_index);
        }
        const Op op =
            op_at(body, BodyOffset{::fixy::narrow<uint32_t>(position).expect("a position in a body fits 32 bits")});
        if (detector.check(kAlloc, SchemaHash{op.schema}, ShapeHash{op.shape}))
            static_cast<void>(
                boundaries.append(Boundary{op_index, detector.last_completed_len, detector.boundary_source()})
                    .expect("the boundaries of one feed fit kBoundaryCapacity"));
    }
    return boundaries;
}

// One training iteration of the recorded MLP of three equal layers: its
// forward, then 20 ops of the loss, the backward and the step.  The step mark
// folds into the first op of the forward.
inline constexpr std::size_t kTrainOps = kMlpOps + 20;

[[nodiscard]] ::fixy::FixedList<Op, kTrainOps> train_body() {
    ::fixy::FixedList<Op, kTrainOps> body{};
    bool is_first = true;
    for (const Op op : inference_mlp_body()) {
        const Op kept = is_first ? Op{op.schema, op.shape ^ kIterationBit} : op;
        static_cast<void>(body.append(kept).expect("the training iteration has 66 ops"));
        is_first = false;
    }
    for (uint64_t tail = 0; tail < 20; ++tail)
        static_cast<void>(body.append(Op{0x900 + tail, 0x90}).expect("the training iteration has 66 ops"));
    return body;
}

constexpr ::fixy::FixedArray<BodyMark, 1> kStepMark{BodyMark{MarkKind::iteration_entry, 0}};

// Each boundary of the feed is one iteration of length, from a mark of the
// source.
void assert_each_boundary_is(Boundaries const& boundaries, std::size_t length, BoundarySource source) {
    CRUCIBLE_TEST_ASSERT(kTest, boundaries.size() != 0);
    for (const Boundary& boundary : boundaries) {
        CRUCIBLE_TEST_ASSERT(kTest, boundary.length == length && boundary.source == source);
        CRUCIBLE_TEST_ASSERT(kTest, (boundary.op_index + 1 - K) % length == 0);
    }
}

// The step marks of a training loop of three equal layers cut the whole
// iteration from its first boundary, with no layer square before it.  The
// first boundary comes when the second iteration ends, as two equal
// iterations prove it.
void test_step_marks_cut_three_equal_layers() {
    const auto body = train_body();
    IterationDetector d;
    const Boundaries boundaries = feed_marked(d, body.view(), kStepMark.view(), Iterations{20});
    assert_each_boundary_is(boundaries, kTrainOps, BoundarySource::iteration_mark);
    CRUCIBLE_TEST_ASSERT(kTest, boundary_at(boundaries, 0).op_index == 2 * kTrainOps + K - 1);
    CRUCIBLE_TEST_ASSERT(kTest, boundaries.size() == 18);
    ::fixy::check::pass(kTest, "  test_step_marks_cut_layers:      PASSED\n");
}

// The steps of two optimizers give two marks in each iteration.  The nearer
// mark names no square, and the mark two back does, so each boundary is one
// whole iteration, and no two boundaries overlap.
void test_two_step_marks_in_one_iteration() {
    ::fixy::FixedList<Op, 55> body{};
    for (uint64_t op = 0; op < 55; ++op) {
        const uint64_t bit = op == 0 || op == 30 ? kIterationBit : 0;
        static_cast<void>(body.append(Op{0xA00 + op, 0xA0 ^ bit}).expect("the iteration has 55 ops"));
    }
    constexpr ::fixy::FixedArray<BodyMark, 2> kTwoSteps{BodyMark{MarkKind::iteration_entry, 0},
                                                        BodyMark{MarkKind::iteration_entry, 30}};
    IterationDetector d;
    const Boundaries boundaries = feed_marked(d, body.view(), kTwoSteps.view(), Iterations{20});
    CRUCIBLE_TEST_ASSERT(kTest, boundaries.size() > 10);
    for (std::size_t position = 1; position < boundaries.size(); ++position) {
        CRUCIBLE_TEST_ASSERT(
            kTest, boundary_at(boundaries, position).op_index - boundary_at(boundaries, position - 1).op_index == 55);
    }
    for (const Boundary& boundary : boundaries)
        CRUCIBLE_TEST_ASSERT(kTest, boundary.length == 55 && boundary.source == BoundarySource::iteration_mark);
    ::fixy::check::pass(kTest, "  test_two_step_marks:             PASSED\n");
}

// Gradient accumulation: four forwards and their backwards, each with a
// forward mark, then one step.  The forward marks alone cut one micro-batch,
// whose square holds inside the accumulation.  The step mark is the stronger
// source, so each boundary is the four micro-batches and the step.
inline constexpr std::size_t kMicroOps = kMlpOps + 10;
inline constexpr std::size_t kMicroBatches = 4;
inline constexpr std::size_t kAccumulationOps = kMicroBatches * kMicroOps + 5;

[[nodiscard]] ::fixy::FixedList<Op, kAccumulationOps> accumulation_body() {
    ::fixy::FixedList<Op, kAccumulationOps> body{};
    const auto forward = inference_mlp_body();
    for (std::size_t micro = 0; micro < kMicroBatches; ++micro) {
        bool is_first = true;
        for (const Op op : forward) {
            const uint64_t bits = !is_first ? 0 : micro == 0 ? kForwardBit | kIterationBit : kForwardBit;
            static_cast<void>(body.append(Op{op.schema, op.shape ^ bits}).expect("the iteration has 229 ops"));
            is_first = false;
        }
        for (uint64_t backward = 0; backward < 10; ++backward)
            static_cast<void>(body.append(Op{0xB00 + backward, 0xB0}).expect("the iteration has 229 ops"));
    }
    for (uint64_t step = 0; step < 5; ++step)
        static_cast<void>(body.append(Op{0xC00 + step, 0xC0}).expect("the iteration has 229 ops"));
    return body;
}

void test_gradient_accumulation_cuts_at_the_step() {
    const auto body = accumulation_body();
    constexpr ::fixy::FixedArray<BodyMark, 5> kMarks{
        BodyMark{MarkKind::iteration_entry, 0}, BodyMark{MarkKind::forward_entry, 0},
        BodyMark{MarkKind::forward_entry, kMicroOps}, BodyMark{MarkKind::forward_entry, 2 * kMicroOps},
        BodyMark{MarkKind::forward_entry, 3 * kMicroOps}};
    IterationDetector d;
    const Boundaries boundaries = feed_marked(d, body.view(), kMarks.view(), Iterations{8});
    assert_each_boundary_is(boundaries, kAccumulationOps, BoundarySource::iteration_mark);

    // The forward marks alone cut a micro-batch, the reason the step mark is
    // the stronger source.
    const ::fixy::View<BodyMark const> forward_only = kMarks.view().window(1, 4).expect("four forward marks");
    IterationDetector forward_detector;
    const Boundaries micro = feed_marked(forward_detector, body.view(), forward_only, Iterations{8});
    CRUCIBLE_TEST_ASSERT(kTest, micro.size() != 0 && boundary_at(micro, 0).length == kMicroOps
                                    && boundary_at(micro, 0).source == BoundarySource::forward_mark);
    ::fixy::check::pass(kTest, "  test_gradient_accumulation:      PASSED\n");
}

// Iterations of two lengths in turn give a boundary of the two together, from
// the mark two back.  Iterations that never repeat give no boundary.
void test_marked_iterations_of_other_lengths() {
    ::fixy::FixedList<Op, 50> pair{};
    for (uint64_t op = 0; op < 50; ++op) {
        const uint64_t bit = op == 0 || op == 20 ? kIterationBit : 0;
        static_cast<void>(pair.append(Op{0xD00 + op, 0xD0 ^ bit}).expect("two iterations of 50 ops"));
    }
    constexpr ::fixy::FixedArray<BodyMark, 2> kPairMarks{BodyMark{MarkKind::iteration_entry, 0},
                                                         BodyMark{MarkKind::iteration_entry, 20}};
    IterationDetector d;
    const Boundaries boundaries = feed_marked(d, pair.view(), kPairMarks.view(), Iterations{12});
    assert_each_boundary_is(boundaries, 50, BoundarySource::iteration_mark);

    // Ten iterations of 30 new ops each, with a step mark at each start.
    IterationDetector never;
    uint64_t op_index = 0;
    std::size_t reported = 0;
    for (uint64_t iteration = 0; iteration < 10; ++iteration) {
        for (uint64_t op = 0; op < 30; ++op, ++op_index) {
            if (op == 0) never.note_mark(MarkKind::iteration_entry, op_index, op_index);
            reported += never.check(kAlloc, SchemaHash{0xE000 + iteration * 64 + op}, ShapeHash{0xE0}) ? 1u : 0u;
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, reported == 0);
    ::fixy::check::pass(kTest, "  test_marks_of_other_lengths:     PASSED\n");
}

// A source whose marks stop gives the boundaries back to the periodicity
// search after twice its widest gap, and the stream keeps its iterations.
void test_a_source_that_stops_falls_back() {
    const auto body = train_body();
    IterationDetector d;
    const Boundaries marked = feed_marked(d, body.view(), kStepMark.view(), Iterations{6});
    assert_each_boundary_is(marked, kTrainOps, BoundarySource::iteration_mark);
    const Boundaries after = feed_marked(d, body.view(), kStepMark.view(), Iterations{12}, Marking::Withheld);
    CRUCIBLE_TEST_ASSERT(kTest, d.source() == BoundarySource::periodicity);
    CRUCIBLE_TEST_ASSERT(kTest, after.size() > 4);
    const Boundary last = boundary_at(after, after.size() - 1);
    CRUCIBLE_TEST_ASSERT(kTest, last.length == kTrainOps && last.source == BoundarySource::periodicity);
    ::fixy::check::pass(kTest, "  test_a_source_that_stops:        PASSED\n");
}

// The search after a source that stopped starts with a table of the whole
// history.  So its first op finds the iterations that came while the marks lived,
// and it waits for no new one.
void test_the_search_after_the_marks_knows_the_history() {
    constexpr uint64_t kOps = 30;
    constexpr uint64_t kLastMark = 5 * kOps;
    IterationDetector d;
    uint64_t first_of_search = 0;
    for (uint64_t op_index = 0; op_index < 9 * kOps && first_of_search == 0; ++op_index) {
        if (op_index % kOps == 0 && op_index <= kLastMark) d.note_mark(MarkKind::iteration_entry, op_index, op_index);
        const bool is_boundary = d.check(kAlloc, SchemaHash{0xF000 + op_index % kOps}, ShapeHash{0xF0});
        if (is_boundary && d.boundary_source() == BoundarySource::periodicity) first_of_search = op_index;
    }
    // The marks live for two gaps after the last one.  The next op gives the
    // boundaries to the search, and the op after it is the first one that searches.
    CRUCIBLE_TEST_ASSERT(kTest, first_of_search == kLastMark + 2 * kOps + 1 && d.last_completed_len == kOps);
    ::fixy::check::pass(kTest, "  test_search_after_the_marks:     PASSED\n");
}

// A period of three copies of a pair holds each window three times.  The newest
// mark stands at the last op of the body, whose window is a later copy of the
// second one.  Such a mark names no phase, so the iteration starts at the first op of
// the body, and the search reports it at once.
void test_a_mark_at_a_later_copy_names_no_phase() {
    IterationDetector d;
    uint64_t op_index = 0;
    bool is_boundary = false;
    for (; op_index < 40 && !is_boundary; ++op_index) {
        if (op_index == 0 || op_index == 5) d.note_mark(MarkKind::forward_entry, op_index, op_index);
        is_boundary = d.check(kAlloc, SchemaHash{0xF100 + op_index % 2}, ShapeHash{0xF1});
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_boundary && d.boundary_source() == BoundarySource::periodicity);
    CRUCIBLE_TEST_ASSERT(kTest, d.last_completed_len == 6 && d.period_root_ == 2 && d.phase_is_unique);
    // The marks live for two gaps of 5 ops after op 5, so op 16 is the first one that
    // searches.  The body holds the ops 6 to 11.
    CRUCIBLE_TEST_ASSERT(kTest, op_index == 17 && d.next_boundary_ == 12 + 6);
    ::fixy::check::pass(kTest, "  test_mark_at_a_later_copy:       PASSED\n");
}

// A restart after a divergence keeps the source of marks: the stream resumes
// at the second op of the first hidden layer, and the periodicity search would
// report a layer square of 12 ops before the next step mark.  The marks keep
// their rate, so each boundary after the restart is a whole iteration at a
// step mark.
void test_a_restart_keeps_the_source_of_marks() {
    const auto body = train_body();
    IterationDetector d;
    const Boundaries before = feed_marked(d, body.view(), kStepMark.view(), Iterations{4});
    assert_each_boundary_is(before, kTrainOps, BoundarySource::iteration_mark);
    d.restart_after_divergence(kDivergentOp);
    CRUCIBLE_TEST_ASSERT(kTest, d.refuted_count_ == 0);
    const Boundaries after =
        feed_marked(d, body.view(), kStepMark.view(), Iterations{10}, Marking::Given, BodyOffset{1});
    CRUCIBLE_TEST_ASSERT(kTest, after.size() != 0);
    for (const Boundary& boundary : after)
        CRUCIBLE_TEST_ASSERT(kTest, boundary.length == kTrainOps && boundary.source == BoundarySource::iteration_mark);
    ::fixy::check::pass(kTest, "  test_a_restart_keeps_marks:      PASSED\n");
}

// How a forward of a loop of forwards ends for the detector.
enum class ForwardExit : std::uint8_t {
    // An exit after the last op.
    Whole,
    // An exit after an error, or after an op that the stream does not hold.
    Broken,
    // No exit: grad mode is on, or the queue of the marks lost it.
    Missing,
};

// Whether the entry of a forward of a loop reaches the detector.
enum class ForwardEntry : std::uint8_t {
    Given,
    Lost,
};

// A stream of forwards with the ops of the program between them.  It gives the
// detector the marks and the ops as the detect stage does: an op between two
// forwards goes to no check().
class ForwardLoop {
public:
    using ModelNumber = IterationDetector::ModelNumber;

    // Runs a forward, and gives the length of the iteration that its exit
    // reports, or 0.  A boundary that an op of the forward reports adds to
    // boundaries.
    uint32_t run_forward(::fixy::View<Op const> body, ForwardExit exit = ForwardExit::Whole,
                         ForwardEntry entry = ForwardEntry::Given, ModelNumber model = ModelNumber{0}) {
        if (entry == ForwardEntry::Given) detector.note_mark(MarkKind::forward_entry, next_op_, next_op_);
        for (const Op op : body)
            give_op(op);
        if (exit == ForwardExit::Missing) return 0;
        const bool is_iteration =
            detector.end_forward({.length = ::fixy::narrow<uint32_t>(body.size()).expect("a body of some ops"),
                                  .model = model,
                                  .is_whole = exit == ForwardExit::Whole,
                                  .use = {}});
        if (!is_iteration) return 0;
        CRUCIBLE_TEST_ASSERT(kTest, detector.boundary_source() == BoundarySource::forward_mark);
        return detector.last_completed_len;
    }

    // Runs count ops of the program that no earlier op equals.
    void run_other_ops(uint32_t count) {
        for (uint32_t op = 0; op < count; ++op)
            give_op(Op{0xF0000 + next_op_, 0xF0});
    }

    void give_op(Op op) {
        const uint64_t op_index = next_op_++;
        if (detector.is_between_forwards()) return;
        if (detector.check(kAlloc, SchemaHash{op.schema}, ShapeHash{op.shape}))
            static_cast<void>(
                boundaries.append(Boundary{op_index, detector.last_completed_len, detector.boundary_source()})
                    .expect("the boundaries of one feed fit kBoundaryCapacity"));
    }

    // The absolute index of the next op of the stream.
    [[nodiscard]] uint64_t next_op() const { return next_op_; }

    IterationDetector detector{};
    Boundaries boundaries{};

private:
    uint64_t next_op_ = 0;
};

// The exits of the forwards cut the iterations: from the second forward on,
// each exit reports the forward, although the ops between two forwards change
// each time.  No op reports a boundary of its own, and the detector keeps no
// op of the program between two forwards.
void test_exits_cut_the_forwards() {
    const auto body = marked_mlp_body();
    ForwardLoop loop{};
    for (uint32_t call = 0; call < 40; ++call) {
        CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == (call == 0 ? 0u : kMlpOps));
        const uint64_t held = loop.detector.pos_;
        loop.run_other_ops(call % 7);
        CRUCIBLE_TEST_ASSERT(kTest, loop.detector.pos_ == held && loop.detector.oldest_claimable() == held);
    }
    CRUCIBLE_TEST_ASSERT(kTest, loop.boundaries.size() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, loop.detector.source() == BoundarySource::forward_mark);
    ::fixy::check::pass(kTest, "  test_exits_cut_the_forwards:     PASSED\n");
}

// A forward of fewer than K ops is an iteration too.
void test_exits_cut_short_forwards() {
    const auto mlp = marked_mlp_body();
    for (uint32_t length = 1; length <= K; ++length) {
        const auto body = mlp.view().window(0, length).expect("a window of the MLP");
        ForwardLoop loop{};
        for (uint32_t call = 0; call < 12; ++call) {
            CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body) == (call == 0 ? 0u : length));
            loop.run_other_ops(3);
        }
        CRUCIBLE_TEST_ASSERT(kTest, loop.boundaries.size() == 0);
    }
    ::fixy::check::pass(kTest, "  test_exits_cut_short_forwards:   PASSED\n");
}

// Two sizes that take turns each give an iteration, because the detector
// compares a forward with the newest FORWARDS_HELD ones.  Forwards that differ
// in their last op alone, and forwards of two models with the same ops, are no
// iteration.
void test_exits_compare_forwards_of_one_model() {
    const auto first = marked_mlp_body();
    ::fixy::FixedList<Op, kMlpOps> second{};
    for (const Op op : first)
        static_cast<void>(second.append(Op{op.schema, op.shape ^ 0x51}).expect("the MLP has 46 ops"));
    ForwardLoop turns{};
    for (uint32_t call = 0; call < 20; ++call) {
        const auto body = call % 2 == 0 ? first.view() : second.view();
        CRUCIBLE_TEST_ASSERT(kTest, turns.run_forward(body) == (call < 2 ? 0u : kMlpOps));
        turns.run_other_ops(2);
    }

    ForwardLoop never{};
    for (uint64_t call = 0; call < 20; ++call) {
        ::fixy::FixedList<Op, kMlpOps> other_end{};
        for (const Op op : first.view().window(0, kMlpOps - 1).expect("the ops before the last one"))
            static_cast<void>(other_end.append(op).expect("the MLP has 46 ops"));
        static_cast<void>(other_end.append(Op{0x7000 + call, 0x70}).expect("the MLP has 46 ops"));
        CRUCIBLE_TEST_ASSERT(kTest, never.run_forward(other_end.view()) == 0);
    }

    using ModelNumber = ForwardLoop::ModelNumber;
    ForwardLoop models{};
    const auto run_model = [&models, &first](ModelNumber model) {
        return models.run_forward(first.view(), ForwardExit::Whole, ForwardEntry::Given, model);
    };
    CRUCIBLE_TEST_ASSERT(kTest, run_model(ModelNumber{0}) == 0 && run_model(ModelNumber{1}) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, run_model(ModelNumber{0}) == kMlpOps && run_model(ModelNumber{1}) == kMlpOps);

    // More models than the held forwards take turns.  The second forward of
    // each one is an iteration, and one with another op is none.
    constexpr uint8_t kModels = 3 * IterationDetector::FORWARDS_HELD;
    for (uint8_t model = 2; model < kModels; ++model)
        CRUCIBLE_TEST_ASSERT(kTest, run_model(ModelNumber{model}) == 0);
    for (uint8_t model = 2; model < kModels; ++model)
        CRUCIBLE_TEST_ASSERT(kTest, run_model(ModelNumber{model}) == kMlpOps);
    const auto shorter = first.view().window(0, kMlpOps - 1).expect("the ops before the last one");
    for (uint8_t model = 2; model < kModels; ++model)
        CRUCIBLE_TEST_ASSERT(
            kTest, models.run_forward(shorter, ForwardExit::Whole, ForwardEntry::Given, ModelNumber{model}) == 0);
    ::fixy::check::pass(kTest, "  test_exits_compare_forwards:     PASSED\n");
}

// The caller can give the exit of a forward and the marks after it at one point
// of the stream, before it asks whose forward the iteration is.  A mark of a step
// clears the held forwards, and the answer stays.  So it does after the exit of a
// forward of another model with no op.  In the other order, the step comes before
// the exit, and the exit gives no iteration.
void test_a_mark_after_an_exit_keeps_the_owner() {
    using ModelNumber = ForwardLoop::ModelNumber;
    const auto body = marked_mlp_body();
    const auto run_model = [&body](ForwardLoop& loop, ForwardExit exit) {
        return loop.run_forward(body.view(), exit, ForwardEntry::Given, ModelNumber{3});
    };
    const auto end_of = [](uint32_t length, ModelNumber model) {
        IterationDetector::ForwardEnd end{};
        end.length = length;
        end.model = model;
        end.is_whole = true;
        return end;
    };
    for (const MarkKind mark : ::fixy::FixedArray<MarkKind, 2>{MarkKind::iteration_entry, MarkKind::forward_entry}) {
        ForwardLoop loop{};
        CRUCIBLE_TEST_ASSERT(kTest, run_model(loop, ForwardExit::Whole) == 0);
        CRUCIBLE_TEST_ASSERT(kTest, run_model(loop, ForwardExit::Whole) == kMlpOps);
        loop.detector.note_mark(mark, loop.next_op(), loop.next_op());
        CRUCIBLE_TEST_ASSERT(kTest, !loop.detector.end_forward(end_of(0, ModelNumber{5})));
        const IterationDetector::ForwardOwner owner = loop.detector.last_forward();
        CRUCIBLE_TEST_ASSERT(kTest, owner.is_forward && owner.model == ModelNumber{3});
        CRUCIBLE_TEST_ASSERT(kTest, loop.detector.last_completed_len == kMlpOps);
    }
    ForwardLoop step_first{};
    CRUCIBLE_TEST_ASSERT(kTest, run_model(step_first, ForwardExit::Whole) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, run_model(step_first, ForwardExit::Missing) == 0);
    step_first.detector.note_mark(MarkKind::iteration_entry, step_first.next_op(), step_first.next_op());
    CRUCIBLE_TEST_ASSERT(kTest, !step_first.detector.end_forward(end_of(kMlpOps, ModelNumber{3})));
    ::fixy::check::pass(kTest, "  test_a_mark_keeps_the_owner:     PASSED\n");
}

// A forward that ended with an error, one whose entry was lost and one whose
// exit was lost give no iteration, and no later exit joins the ops of two
// forwards.  Whole forwards after them give their iteration again.
void test_a_broken_forward_and_a_lost_mark_join_nothing() {
    const auto body = marked_mlp_body();
    ForwardLoop loop{};
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == kMlpOps);
    for (uint32_t round = 0; round < 3; ++round) {
        loop.run_other_ops(4);
        const auto half = body.view().window(0, 20).expect("the first ops of the MLP");
        CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(half, ForwardExit::Broken) == 0);
        loop.run_other_ops(4);
        CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == kMlpOps);
        loop.run_other_ops(4);
        CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view(), ForwardExit::Whole, ForwardEntry::Lost) == 0);
        loop.run_other_ops(4);
        CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == kMlpOps);
    }
    CRUCIBLE_TEST_ASSERT(kTest, loop.boundaries.size() == 0);

    // The exit of one forward is lost, and so is the entry of the next one:
    // the exit after them would name the ops of both.
    loop.run_other_ops(4);
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view(), ForwardExit::Missing) == 0);
    loop.run_other_ops(4);
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view(), ForwardExit::Whole, ForwardEntry::Lost) == 0);
    loop.run_other_ops(4);
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == kMlpOps);

    // The exit of one forward is lost alone.
    loop.run_other_ops(4);
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view(), ForwardExit::Missing) == 0);
    loop.run_other_ops(4);
    static_cast<void>(loop.run_forward(body.view()));
    loop.run_other_ops(4);
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == kMlpOps);
    CRUCIBLE_TEST_ASSERT(kTest, loop.boundaries.size() == 0);
    ::fixy::check::pass(kTest, "  test_broken_and_lost_marks:      PASSED\n");
}

// A forward with grad mode on has no exit, and its iteration goes on through
// the backward.  The forward marks cut such iterations as they do with no exit
// before them, also after forwards that had an exit.
void test_forwards_with_no_exit_go_on_to_the_next_entry() {
    const auto body = marked_mlp_body();
    ForwardLoop loop{};
    for (uint32_t call = 0; call < 4; ++call) {
        static_cast<void>(loop.run_forward(body.view()));
        loop.run_other_ops(3);
    }
    CRUCIBLE_TEST_ASSERT(kTest, loop.boundaries.size() == 0);
    for (uint32_t step = 0; step < 8; ++step) {
        static_cast<void>(loop.run_forward(body.view(), ForwardExit::Missing));
        for (uint64_t backward = 0; backward < 10; ++backward)
            loop.give_op(Op{0xB00 + backward, 0xB0});
    }
    CRUCIBLE_TEST_ASSERT(kTest, loop.boundaries.size() == 6);
    for (const Boundary& boundary : loop.boundaries)
        CRUCIBLE_TEST_ASSERT(kTest, boundary.length == kMlpOps + 10 && boundary.source == BoundarySource::forward_mark);
    ::fixy::check::pass(kTest, "  test_forwards_with_no_exit:      PASSED\n");
}

// The iteration marks of an optimizer are the stronger source: a forward with
// an exit inside a training iteration cuts nothing, and each boundary is one
// whole iteration.  When the steps stop, the exits cut the forwards.
void test_iteration_marks_are_stronger_than_exits() {
    const auto body = marked_mlp_body();
    ForwardLoop loop{};
    for (uint32_t step = 0; step < 8; ++step) {
        loop.detector.note_mark(MarkKind::iteration_entry, loop.next_op(), loop.next_op());
        loop.give_op(Op{0xE00, 0xE0 ^ kIterationBit});
        CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == 0);
        for (uint64_t backward = 0; backward < 10; ++backward)
            loop.give_op(Op{0xB00 + backward, 0xB0});
    }
    CRUCIBLE_TEST_ASSERT(kTest, loop.boundaries.size() == 6);
    for (const Boundary& boundary : loop.boundaries)
        CRUCIBLE_TEST_ASSERT(kTest,
                             boundary.length == kMlpOps + 11 && boundary.source == BoundarySource::iteration_mark);
    uint32_t forwards = 0;
    for (uint32_t call = 0; call < 10; ++call) {
        forwards += loop.run_forward(body.view()) == kMlpOps ? 1u : 0u;
        loop.run_other_ops(3);
    }
    CRUCIBLE_TEST_ASSERT(kTest, forwards >= 5 && loop.boundaries.size() <= 7);
    ::fixy::check::pass(kTest, "  test_iteration_marks_stronger:   PASSED\n");
}

// A restart inside a forward loses its entry, so its exit gives no iteration.
// The next forward starts the search again.
void test_a_restart_inside_a_forward_gives_no_iteration() {
    const auto body = marked_mlp_body();
    ForwardLoop loop{};
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == kMlpOps);
    loop.detector.note_mark(MarkKind::forward_entry, loop.next_op(), loop.next_op());
    loop.give_op(op_at(body.view(), BodyOffset{0}));
    loop.detector.restart_after_divergence(kDivergentOp);
    const auto rest = body.view().window(2, kMlpOps - 2).expect("the ops after the divergent one");
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(rest, ForwardExit::Broken, ForwardEntry::Lost) == 0);
    loop.run_other_ops(5);
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_forward(body.view()) == kMlpOps);
    CRUCIBLE_TEST_ASSERT(kTest, loop.boundaries.size() == 0);
    ::fixy::check::pass(kTest, "  test_a_restart_inside_forward:   PASSED\n");
}

void test_refuted_period_survives_divergence_restart() {
    // What the runtime does: the detector accepts the layer square, the
    // foreground replays it, diverges at the head layer and restarts the
    // detector from the op after the divergent one. The restart lands inside
    // an iteration. Without the refuted set the detector finds the same
    // layer square again from there, and the cycle never ends.
    const auto body = inference_mlp_body();
    IterationDetector d;

    uint64_t op_index = 0;
    bool accepted_layer = false;
    for (; op_index < 46 * 4; ++op_index) {
        const Op op = op_at(body.view(), BodyOffset{static_cast<uint32_t>(op_index % 46)});
        if (d.check(kAlloc, SchemaHash{op.schema}, ShapeHash{op.shape}) && d.last_completed_len == 12) {
            accepted_layer = true;
            break;
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, accepted_layer);
    CRUCIBLE_TEST_ASSERT(kTest, d.phase_is_unique);

    d.restart_after_divergence(kDivergentOp);
    CRUCIBLE_TEST_ASSERT(kTest, d.refuted_count_ == 1);
    CRUCIBLE_TEST_ASSERT(kTest, d.signature_len.get() == 0);

    // Resume one op into a hidden layer.
    const Boundaries boundaries = feed(d, body.view(), Iterations{20}, StreamOp{0}, BodyOffset{13});
    CRUCIBLE_TEST_ASSERT(kTest, boundaries.size() != 0);
    for (const auto& boundary : boundaries)
        CRUCIBLE_TEST_ASSERT(kTest, boundary.length == 46);
    assert_settles_on(boundaries, Period{46}, TailCount{boundaries.size() - 1});
    ::fixy::check::pass(kTest, "  test_refuted_survives_restart:   PASSED\n");
}

void test_divergence_after_a_second_period_refutes_nothing() {
    // The layer square is reported and published, the detector then sees it
    // break and accepts the true period. The foreground was replaying the
    // layer region, and that is what diverges. The restart must not refute
    // the true period, or the next search can only find two iterations.
    const auto body = inference_mlp_body();
    constexpr ::fixy::FixedArray<bool, 2> kTruePeriodReported{false, true};
    for (const bool true_period_reported : kTruePeriodReported) {
        IterationDetector d;
        uint64_t op_index = 0;
        for (; op_index < 46 * 6; ++op_index) {
            const Op op = op_at(body.view(), BodyOffset{static_cast<uint32_t>(op_index % 46)});
            const bool fired = d.check(kAlloc, SchemaHash{op.schema}, ShapeHash{op.shape});
            if (d.period_ == 46 && (!true_period_reported || fired)) break;
        }
        CRUCIBLE_TEST_ASSERT(kTest, d.period_ == 46);
        CRUCIBLE_TEST_ASSERT(kTest, d.refuted_count_ == 1);

        d.restart_after_divergence(kDivergentOp);
        CRUCIBLE_TEST_ASSERT(kTest, d.refuted_count_ == 1);
        const Boundaries boundaries = feed(d, body.view(), Iterations{20}, StreamOp{0}, BodyOffset{13});
        for (const auto& boundary : boundaries)
            CRUCIBLE_TEST_ASSERT(kTest, boundary.length == 46);
        assert_settles_on(boundaries, Period{46}, TailCount{boundaries.size() - 1});
    }
    ::fixy::check::pass(kTest, "  test_second_period_not_refuted:  PASSED\n");
}

void test_gap_in_the_recording_does_not_refute() {
    // The foreground records nothing while it aligns or replays, so the
    // stream the detector sees can skip ops with no restart. The gap breaks
    // the true period once. It must hold again afterwards.
    ::fixy::FixedList<Op, 8> body{};
    for (uint64_t i = 0; i < 8; ++i)
        static_cast<void>(body.append(Op{0x100 + i, 0x200 + i}).expect("the body has 8 ops"));
    IterationDetector d;
    const Boundaries before = feed(d, body.view(), Iterations{4});
    CRUCIBLE_TEST_ASSERT(kTest, before.size() != 0);
    // Resume three ops into an iteration.
    const Boundaries after = feed(d, body.view(), Iterations{20}, StreamOp{0}, BodyOffset{3});
    CRUCIBLE_TEST_ASSERT(kTest, !d.is_refuted(8, d.period_body_sum_));
    assert_settles_on(after, Period{8}, TailCount{10});
    ::fixy::check::pass(kTest, "  test_gap_does_not_refute:        PASSED\n");
}

// A body of at most seven ops, and the period that its stream settles on.  The
// ops after the length are empty, and no feed reads them.
using ShortOps = ::fixy::FixedArray<Op, 7>;
struct ShortBody {
    ShortOps ops{};
    std::size_t length = 0;
    Period period{};
};

void test_short_periods() {
    // A period below K gets its smallest multiple that is K or more.
    const Op empty{};
    const ::fixy::FixedArray<ShortBody, 6> bodies{
        ShortBody{.ops = ShortOps{Op{1, 0}, empty, empty, empty, empty, empty, empty},
                  .length = 1,
                  .period = Period{5}},  // 1 -> 5
        ShortBody{.ops = ShortOps{Op{1, 0}, Op{2, 0}, empty, empty, empty, empty, empty},
                  .length = 2,
                  .period = Period{6}},  // 2 -> 6
        ShortBody{.ops = ShortOps{Op{1, 0}, Op{2, 0}, Op{3, 0}, empty, empty, empty, empty},
                  .length = 3,
                  .period = Period{6}},  // 3 -> 6
        ShortBody{.ops = ShortOps{Op{1, 0}, Op{2, 0}, Op{1, 0}, Op{2, 0}, Op{3, 0}, Op{3, 0}, empty},
                  .length = 6,
                  .period = Period{6}},  // 6
        ShortBody{.ops = ShortOps{Op{1, 0}, Op{2, 0}, Op{1, 0}, Op{2, 0}, Op{1, 0}, Op{2, 0}, Op{3, 0}},
                  .length = 7,
                  .period = Period{7}},  // 7
        ShortBody{.ops = ShortOps{Op{1, 0}, Op{1, 0}, Op{1, 0}, Op{1, 0}, Op{1, 0}, Op{2, 0}, empty},
                  .length = 6,
                  .period = Period{6}},  // 6, the signature is five equal ops
    };
    for (const ShortBody& short_body : bodies) {
        const ::fixy::View<Op const> body =
            short_body.ops.view().window(0, short_body.length).expect("the length of a body is at most seven");
        CRUCIBLE_TEST_ASSERT(kTest, expected_period(body) == short_body.period);
        IterationDetector d;
        const auto iterations = static_cast<uint32_t>(400 / body.size());
        const Boundaries boundaries = feed(d, body, Iterations{iterations});
        assert_settles_on(boundaries, short_body.period, TailCount{10});
    }
    ::fixy::check::pass(kTest, "  test_short_periods:              PASSED\n");
}

void test_random_bodies_settle_on_true_period() {
    // Bodies over a three-letter alphabet, so the signature recurs inside
    // the body and layer squares occur by chance. Every stream must settle on
    // its true period whatever offset it starts at.
    uint64_t state = 42;
    uint32_t streams = 0;
    for (uint32_t length = 3; length <= 24; ++length) {
        for (uint32_t trial = 0; trial < 40; ++trial) {
            ::fixy::FixedList<Op, 24> body{};
            for (uint32_t position = 0; position < length; ++position)
                static_cast<void>(
                    body.append(Op{1 + next_random(state) % 3, 0}).expect("a random body has at most 24 ops"));
            const Period period = expected_period(body.view());
            const auto offset = static_cast<uint32_t>(next_random(state) % length);

            IterationDetector d;
            const uint32_t iterations = 12 + 2400 / length;
            const Boundaries boundaries = feed(d, body.view(), Iterations{iterations}, StreamOp{0}, BodyOffset{offset});
            assert_settles_on(boundaries, period, TailCount{8});
            ++streams;
        }
    }
    ::fixy::check::pass(kTest, "  test_random_bodies:              PASSED ({} streams)\n", streams);
}

// Feeds iterations copies of body, then restarts the detector as a divergence
// of the region of the accepted period at divergent_op does, and gives the
// boundaries.
[[nodiscard]] Boundaries feed_then_diverge(IterationDetector& detector, ::fixy::View<Op const> body,
                                           Iterations iterations, IterationDetector::OpKey divergent_op) {
    Boundaries boundaries = feed(detector, body, iterations);
    detector.restart_after_divergence(divergent_op);
    return boundaries;
}

void test_divergence_refutes_a_power_body_and_one_longer_power_is_its_fallback() {
    // A stream of one repeated op gives the period 5, five copies of its root.
    // Each window occurs once in each copy of the root, and each copy is the
    // same op, so the foreground follows the same ops from each copy.  A
    // divergence then refutes the period.  The search accepts the next
    // multiple of the root once.  Its divergence at the same op lifts
    // nothing, and the search accepts no longer power.
    const ::fixy::FixedArray<Op, 1> body{Op{7, 0}};
    IterationDetector d;
    const Boundaries base = feed(d, body.view(), Iterations{30});
    assert_settles_on(base, Period{5}, TailCount{3});
    CRUCIBLE_TEST_ASSERT(kTest, d.phase_is_unique);
    const uint64_t base_sum = d.period_body_sum_;
    d.restart_after_divergence(kDivergentOp);
    CRUCIBLE_TEST_ASSERT(kTest, d.refuted_count_ == 1);
    CRUCIBLE_TEST_ASSERT(kTest, d.is_refuted(5, base_sum));
    const Boundaries fallback = feed_then_diverge(d, body.view(), Iterations{60}, kDivergentOp);
    assert_settles_on(fallback, Period{6}, TailCount{3});
    const Boundaries after = feed(d, body.view(), Iterations{60});
    CRUCIBLE_TEST_ASSERT(kTest, after.size() == 0);
    ::fixy::check::pass(kTest, "  test_power_body_refuted:         PASSED\n");
}

// The body of 8 distinct ops of the tests of events after acceptance.
[[nodiscard]] ::fixy::FixedList<Op, 8> distinct_body() {
    ::fixy::FixedList<Op, 8> body{};
    for (uint64_t i = 0; i < 8; ++i)
        static_cast<void>(body.append(Op{0x300 + i, 0x400 + i}).expect("the body has 8 ops"));
    return body;
}

void test_a_second_divergence_at_the_same_op_leaves_no_period_until_reset() {
    // An event that repeats at one op.  It refutes the true period of 8 ops,
    // and the stream gets the fallback of 16 ops, two iterations.  It refutes
    // the fallback too.  The two divergences are at one op, so they lift
    // nothing.  Each longer power is skipped, so the stream has no period
    // until reset().
    const auto body = distinct_body();
    IterationDetector d;
    const Boundaries before = feed_then_diverge(d, body.view(), Iterations{4}, kDivergentOp);
    CRUCIBLE_TEST_ASSERT(kTest, before.size() != 0);
    const Boundaries fallback = feed(d, body.view(), Iterations{40});
    assert_settles_on(fallback, Period{16}, TailCount{10});
    CRUCIBLE_TEST_ASSERT(kTest, d.phase_is_unique);
    d.restart_after_divergence(kDivergentOp);
    const Boundaries after = feed(d, body.view(), Iterations{80});
    CRUCIBLE_TEST_ASSERT(kTest, after.size() == 0);
    d.reset();
    const Boundaries fresh = feed(d, body.view(), Iterations{20});
    assert_settles_on(fresh, Period{8}, TailCount{10});
    ::fixy::check::pass(kTest, "  test_same_op_leaves_no_period:   PASSED\n");
}

void test_a_divergence_of_the_fallback_at_another_op_gives_back_the_true_period() {
    // Two one-time events at two ops.  The first refutes the true period of
    // 8 ops, and the stream gets the fallback of 16 ops.  The second makes
    // the fallback diverge at another op, so it lifts the refutation of the
    // true period, and the stream gets its true period again.
    const auto body = distinct_body();
    IterationDetector d;
    const Boundaries before = feed(d, body.view(), Iterations{4});
    CRUCIBLE_TEST_ASSERT(kTest, before.size() != 0);
    CRUCIBLE_TEST_ASSERT(kTest, d.period_ == 8);
    const uint64_t true_sum = d.period_body_sum_;
    d.restart_after_divergence(kDivergentOp);
    CRUCIBLE_TEST_ASSERT(kTest, d.is_refuted(8, true_sum));

    const Boundaries fallback = feed(d, body.view(), Iterations{40});
    assert_settles_on(fallback, Period{16}, TailCount{10});
    const uint64_t fallback_sum = d.period_body_sum_;
    d.restart_after_divergence(kOtherDivergentOp);
    CRUCIBLE_TEST_ASSERT(kTest, !d.is_refuted(8, true_sum));
    CRUCIBLE_TEST_ASSERT(kTest, d.is_refuted(16, fallback_sum));

    const Boundaries again = feed(d, body.view(), Iterations{40});
    assert_settles_on(again, Period{8}, TailCount{10});
    ::fixy::check::pass(kTest, "  test_other_op_gives_back_period: PASSED\n");
}

void test_two_events_that_repeat_at_two_ops_stop_after_the_lifts() {
    // One event at one op breaks the true period, and an event at another op
    // breaks its fallback.  Each divergence lifts the refutation of the other
    // period, until each period has used its lifts.  The root then has no
    // period until reset().
    const auto body = distinct_body();
    IterationDetector d;
    const Boundaries before = feed(d, body.view(), Iterations{4});
    CRUCIBLE_TEST_ASSERT(kTest, before.size() != 0);
    constexpr uint32_t kMaxDivergences = 2 * IterationDetector::LIFTS_PER_REFUTATION + 2;
    uint32_t divergences = 0;
    for (; divergences <= kMaxDivergences; ++divergences) {
        // The even divergences break the true period, the odd ones the fallback.
        d.restart_after_divergence(divergences % 2 == 0 ? kDivergentOp : kOtherDivergentOp);
        const Boundaries next = feed(d, body.view(), Iterations{40});
        if (next.size() == 0) break;
        assert_settles_on(next, divergences % 2 == 0 ? Period{16} : Period{8}, TailCount{10});
    }
    CRUCIBLE_TEST_ASSERT(kTest, divergences + 1 == kMaxDivergences);
    d.reset();
    const Boundaries fresh = feed(d, body.view(), Iterations{20});
    assert_settles_on(fresh, Period{8}, TailCount{10});
    ::fixy::check::pass(kTest, "  test_two_events_stop_after_lifts: PASSED ({} divergences)\n", divergences + 1);
}

void test_a_run_of_equal_groups_gives_at_most_two_periods() {
    // The run of 12 equal groups of 6 ops holds a square of each multiple of
    // 6 up to 30.  The group of 6 ops and its fallback of 12 ops break at the
    // end of the run, and each longer multiple is skipped, so the next period
    // is the iteration.
    const auto body = foreach_add_body();
    IterationDetector d;
    const Boundaries boundaries = feed(d, body.view(), Iterations{30});
    for (const auto& boundary : boundaries)
        CRUCIBLE_TEST_ASSERT(kTest, boundary.length == kForeachGroupOps || boundary.length == 2 * kForeachGroupOps
                                        || boundary.length == kForeachOps);
    assert_settles_on(boundaries, Period{static_cast<uint32_t>(kForeachOps)}, TailCount{10});
    ::fixy::check::pass(kTest, "  test_run_gives_two_periods:      PASSED\n");
}

void test_power_of_a_short_root_has_a_unique_phase() {
    // The run of ten equal pairs gives the period 6, three copies of a root
    // of two ops.  Its window occurs once in each copy of the root, so a
    // divergence refutes it, and the next period is the iteration of 21 ops.
    const auto body = fused_adam_body();
    IterationDetector d;
    bool accepted_pairs = false;
    for (uint64_t op_index = 0; op_index < kAdamOps * 4 && !accepted_pairs; ++op_index) {
        const Op op = op_at(body.view(), BodyOffset{static_cast<uint32_t>(op_index % kAdamOps)});
        accepted_pairs = d.check(kAlloc, SchemaHash{op.schema}, ShapeHash{op.shape}) && d.last_completed_len == 6;
    }
    CRUCIBLE_TEST_ASSERT(kTest, accepted_pairs);
    CRUCIBLE_TEST_ASSERT(kTest, d.phase_is_unique);
    const uint64_t body_sum = d.period_body_sum_;
    d.restart_after_divergence(kDivergentOp);
    CRUCIBLE_TEST_ASSERT(kTest, d.is_refuted(6, body_sum));
    const Boundaries boundaries = feed(d, body.view(), Iterations{20});
    for (const auto& boundary : boundaries)
        CRUCIBLE_TEST_ASSERT(kTest, boundary.length == kAdamOps);
    assert_settles_on(boundaries, Period{static_cast<uint32_t>(kAdamOps)}, TailCount{10});
    ::fixy::check::pass(kTest, "  test_short_root_unique_phase:    PASSED\n");
}

void test_equal_groups_replay_through_the_foreground() {
    // The two loops of the vessel plants, with the model of the foreground
    // at two latencies.  Each settles on the region of its iteration.  The
    // loop of _foreach_add diverges two times: from the region of one group,
    // then from its fallback of two groups.  The loop of _fused_adam_
    // diverges one time, because its run of 20 ops holds no square of its
    // fallback of 8 ops.
    const auto foreach_body = foreach_add_body();
    const auto adam_body = fused_adam_body();
    constexpr ::fixy::FixedArray<Uptake, 2> kUptakes{Uptake::AtOnce, Uptake::NextIteration};
    for (const Uptake uptake : kUptakes) {
        IterationDetector foreach_detector;
        const ForegroundRun foreach_run =
            run_with_foreground(foreach_detector, foreach_body.view(), Iterations{40}, uptake);
        CRUCIBLE_TEST_ASSERT(kTest, foreach_run.mode == ForegroundMode::Replays);
        CRUCIBLE_TEST_ASSERT(kTest, foreach_run.region_length == kForeachOps);
        CRUCIBLE_TEST_ASSERT(kTest, foreach_run.divergences == 2);

        IterationDetector adam_detector;
        const ForegroundRun adam_run = run_with_foreground(adam_detector, adam_body.view(), Iterations{40}, uptake);
        CRUCIBLE_TEST_ASSERT(kTest, adam_run.mode == ForegroundMode::Replays);
        CRUCIBLE_TEST_ASSERT(kTest, adam_run.region_length == kAdamOps);
        CRUCIBLE_TEST_ASSERT(kTest, adam_run.divergences == 1);
    }
    ::fixy::check::pass(kTest, "  test_equal_groups_replay:        PASSED\n");
}

void test_two_runs_with_two_tails_settle_within_the_lifts() {
    // A region of one or two groups diverges at the first op of the tail
    // after the run that the foreground replays.  Two runs with two tails
    // thus diverge at two ops, and each divergence can lift the refutation
    // of the other period of the group.  The lifts are bounded, so the loop
    // settles on the region of its iteration.
    const auto body = two_runs_body();
    constexpr uint32_t kMaxDivergences = 2 * IterationDetector::LIFTS_PER_REFUTATION + 2;
    constexpr ::fixy::FixedArray<Uptake, 2> kUptakes{Uptake::AtOnce, Uptake::NextIteration};
    ::fixy::FixedArray<uint32_t, 2> divergences{};
    for (const auto slot : kUptakes.indices()) {
        IterationDetector d;
        const ForegroundRun run = run_with_foreground(d, body.view(), Iterations{40}, kUptakes.at(slot));
        CRUCIBLE_TEST_ASSERT(kTest, run.mode == ForegroundMode::Replays);
        CRUCIBLE_TEST_ASSERT(kTest, run.region_length == kTwoRunsOps);
        CRUCIBLE_TEST_ASSERT(kTest, run.divergences <= kMaxDivergences);
        divergences.set(slot, run.divergences);
    }
    ::fixy::check::pass(kTest, "  test_two_runs_two_tails:         PASSED ({} and {} divergences)\n",
                        divergences.at(::fixy::index<0>()), divergences.at(::fixy::index<1>()));
}

void test_a_period_holds_only_with_a_full_window() {
    // The short path of check() reads no length of the window while a period
    // holds.  The walk feeds random bodies, breaks each period with an op that
    // no body holds, and then restarts after a divergence or resets.  After
    // each op and each restart, a period holds only with a window of K keys.
    uint64_t state = 11;
    IterationDetector d;
    uint32_t ops_in_a_period = 0;
    const auto check_the_window = [&d, &ops_in_a_period]() {
        CRUCIBLE_TEST_ASSERT(kTest, d.period_ == 0 || d.signature_len.get() == K);
        ops_in_a_period += d.period_ != 0 ? 1u : 0u;
    };
    for (uint32_t round = 0; round < 48; ++round) {
        ::fixy::FixedList<Op, 24> body{};
        const auto length = static_cast<uint32_t>(5 + next_random(state) % 20);
        for (uint32_t position = 0; position < length; ++position)
            static_cast<void>(
                body.append(Op{1 + next_random(state) % 4, position % 3}).expect("a random body has at most 24 ops"));
        const uint64_t ops = (3 + next_random(state) % 5) * length;
        for (uint64_t n = 0; n < ops; ++n) {
            const Op op = op_at(body.view(), BodyOffset{static_cast<uint32_t>(n % length)});
            static_cast<void>(d.check(kAlloc, SchemaHash{op.schema}, ShapeHash{op.shape}));
            check_the_window();
        }
        static_cast<void>(d.check(kAlloc, SchemaHash{0x9000 + round}, ShapeHash{}));
        check_the_window();
        const uint64_t next_step = next_random(state) % 3;
        if (next_step == 0) d.restart_after_divergence(kDivergentOp);
        if (next_step == 1) d.reset();
        check_the_window();
    }
    // The walk held a period on some ops, so the check above read the case
    // that the short path takes.
    CRUCIBLE_TEST_ASSERT(kTest, ops_in_a_period > 0);
    ::fixy::check::pass(kTest, "  test_period_needs_full_window:   PASSED ({} ops in a period)\n", ops_in_a_period);
}

// A run of opaque ops of one depth is a run of one key, such as a warm-up of
// refused ops in a row.  Its squares have a body of opaque ops alone, so no
// period is accepted and no boundary fires.  A run of groups with one real op
// in each group repeats a body that holds a real op, so its period holds, and
// the real ops after the opaque run still find their own period.
void test_a_run_of_opaque_ops_gives_no_period() {
    const ShapeHash opaque_shape{0x0A};
    constexpr uint32_t kRun = 8 * K;
    {
        IterationDetector d;
        for (uint32_t op = 0; op < kRun; ++op)
            CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, crucible::kOpaqueOpSchema, opaque_shape));
        CRUCIBLE_TEST_ASSERT(kTest,
                             !d.confirmed && d.boundaries_detected.get() == 0 && "a run of opaque ops gives no period");

        // The real loop after the run settles on its own period.
        const ::fixy::FixedArray<SchemaHash, 5> body{H(31), H(32), H(33), H(34), H(35)};
        uint32_t fired = 0;
        for (uint32_t iteration = 0; iteration < 4; ++iteration) {
            for (const SchemaHash schema : body)
                fired += d.check(kAlloc, schema) ? 1u : 0u;
        }
        CRUCIBLE_TEST_ASSERT(kTest,
                             fired != 0 && d.last_completed_len == 5 && "the real loop after the run finds its period");
    }
    {
        // Each group is one real op and K opaque ops, so each body holds a
        // real op.
        IterationDetector d;
        uint32_t fired = 0;
        for (uint32_t group = 0; group < 4; ++group) {
            fired += d.check(kAlloc, H(77)) ? 1u : 0u;
            for (uint32_t op = 0; op < K; ++op)
                fired += d.check(kAlloc, crucible::kOpaqueOpSchema, opaque_shape) ? 1u : 0u;
        }
        CRUCIBLE_TEST_ASSERT(kTest, fired != 0 && d.last_completed_len == K + 1
                                        && "a group with a real op repeats as a period");
    }
    ::fixy::check::pass(kTest, "  test_a_run_of_opaque_ops_gives_no_period: PASSED\n");
}

void test_reset_clears_everything() {
    IterationDetector d;
    const auto body = inference_mlp_body();
    const Boundaries boundaries = feed(d, body.view(), Iterations{6});
    CRUCIBLE_TEST_ASSERT(kTest, boundaries.size() != 0);
    CRUCIBLE_TEST_ASSERT(kTest, d.refuted_count_ > 0);

    d.reset();
    CRUCIBLE_TEST_ASSERT(kTest, !d.confirmed);
    CRUCIBLE_TEST_ASSERT(kTest, d.signature_len.get() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, d.boundaries_detected.get() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, d.ops_since_boundary.get() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, d.last_completed_len == 0);
    CRUCIBLE_TEST_ASSERT(kTest, d.refuted_count_ == 0);
    for (uint32_t i = 0; i < 4; i++)
        CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(100 + i)));
    CRUCIBLE_TEST_ASSERT(kTest, d.signature_len.get() == 4);
    ::fixy::check::pass(kTest, "  test_reset:                      PASSED\n");
}

// The history and its table grow by one chunk and one bucket at a time, so no op
// moves the ops before it.  A stream of distinct keys holds no period, so the
// history keeps each op.  An accepted period gives the chunks back.
void test_each_op_makes_at_most_one_chunk_and_one_bucket() {
    IterationDetector d;
    CRUCIBLE_TEST_ASSERT(kTest, d.history_chunks() == 0 && d.table_buckets() == 0);
    constexpr uint64_t kOps = 20000;
    for (uint64_t i = 0; i < kOps; i++) {
        const uint64_t chunks = d.history_chunks();
        const uint64_t buckets = d.table_buckets();
        CRUCIBLE_TEST_ASSERT(kTest, !d.check(kAlloc, H(i)));
        CRUCIBLE_TEST_ASSERT(kTest, d.history_chunks() <= chunks + 1 && d.table_buckets() <= buckets + 1);
    }
    CRUCIBLE_TEST_ASSERT(kTest, d.history_chunks() == kOps / 1024 + 1 && d.table_buckets() > 1);
    for (uint64_t i = 0; i < 40; i++)
        static_cast<void>(d.check(kAlloc, H(kOps + i % 8)));
    CRUCIBLE_TEST_ASSERT(kTest, d.confirmed && d.history_chunks() == 1);
    ::fixy::check::pass(kTest, "  test_one_chunk_and_one_bucket:   PASSED\n");
}

// A stream with no period fills the history, and then each op takes the place of the oldest one.  The
// chunks and the buckets stay inside the bounds that the two parts state, and both bounds are close:
// the history gets to all of its ops, and the table to one bucket less than its most slots.
void test_a_full_history_stays_inside_its_bounds() {
    constexpr uint64_t kChunk = 1024;
    constexpr uint64_t kMostOps = crucible::IterationHistory::place_facts().places.raw();
    constexpr uint64_t kMostSlots = crucible::IterationWindowTable::place_facts().places.raw();
    IterationDetector d;
    uint64_t most_chunks = 0;
    uint64_t most_slots = 0;
    for (uint64_t i = 0; i < kMostOps + 4 * kChunk; i++) {
        static_cast<void>(d.check(kAlloc, H(i)));
        most_chunks = ::fixy::max(most_chunks, d.history_chunks());
        most_slots = ::fixy::max(most_slots, d.table_buckets() * kChunk);
    }
    CRUCIBLE_TEST_ASSERT(kTest, !d.confirmed);
    CRUCIBLE_TEST_ASSERT(kTest, most_chunks >= kMostOps / kChunk && most_chunks <= kMostOps / kChunk + 1);
    CRUCIBLE_TEST_ASSERT(kTest, most_slots <= kMostSlots && most_slots + 2 * kChunk > kMostSlots);
    ::fixy::check::pass(kTest, "  test_full_history_bounds:        PASSED\n");
}

// A detector whose first op came after a mark never searched, so it holds no
// table.  After reset() the search starts, and it finds the period.
void test_a_reset_after_marks_starts_the_search() {
    IterationDetector d;
    d.note_mark(IterationDetector::MarkKind::forward_entry, d.pos_, d.pos_);
    for (uint64_t i = 0; i < 40; i++)
        static_cast<void>(d.check(kAlloc, H(i)));
    CRUCIBLE_TEST_ASSERT(kTest, d.source() == IterationDetector::BoundarySource::forward_mark);
    CRUCIBLE_TEST_ASSERT(kTest, d.table_buckets() == 0);
    d.reset();
    for (uint64_t i = 0; i < 40; i++)
        static_cast<void>(d.check(kAlloc, H(i % 8)));
    CRUCIBLE_TEST_ASSERT(kTest, d.confirmed && d.last_completed_len == 8);
    ::fixy::check::pass(kTest, "  test_reset_after_marks:          PASSED\n");
}

// Gives count ops that no earlier op of the detector equals, so the table of its
// search holds more than one bucket after them.
void search_through_new_ops(IterationDetector& detector) {
    constexpr uint64_t kOps = 2000;
    for (uint64_t i = 0; i < kOps; i++)
        CRUCIBLE_TEST_ASSERT(kTest, !detector.check(kAlloc, H(0x10000 + i)));
    CRUCIBLE_TEST_ASSERT(kTest, !detector.confirmed && detector.table_buckets() > 1);
}

// Only the search of the periodicity reads the table, so the end of the search
// frees each bucket: the accept of a period, a mark that takes over, and the
// first exit of a forward.  A period that breaks starts the search again, with
// a table of the whole history.
void test_the_table_holds_no_bucket_outside_the_search() {
    IterationDetector accepted;
    search_through_new_ops(accepted);
    for (uint64_t i = 0; !accepted.confirmed; i++) {
        CRUCIBLE_TEST_ASSERT(kTest, i < 40);
        static_cast<void>(accepted.check(kAlloc, H(i % 8)));
    }
    CRUCIBLE_TEST_ASSERT(kTest, accepted.table_buckets() == 0);
    for (uint64_t i = 0; accepted.confirmed; i++) {
        CRUCIBLE_TEST_ASSERT(kTest, i < 40 && accepted.table_buckets() == 0);
        static_cast<void>(accepted.check(kAlloc, H(100 + i)));
    }
    CRUCIBLE_TEST_ASSERT(kTest, accepted.table_buckets() == 1);

    IterationDetector marked;
    search_through_new_ops(marked);
    marked.note_mark(MarkKind::forward_entry, marked.pos_, marked.pos_);
    CRUCIBLE_TEST_ASSERT(kTest, marked.source() == BoundarySource::forward_mark && marked.table_buckets() == 0);

    IterationDetector exited;
    search_through_new_ops(exited);
    CRUCIBLE_TEST_ASSERT(kTest, !exited.end_forward({}));
    CRUCIBLE_TEST_ASSERT(kTest, exited.is_between_forwards() && exited.table_buckets() == 0);
    ::fixy::check::pass(kTest, "  test_no_bucket_outside_a_search: PASSED\n");
}

void test_typestate_witness_minting() {
    // A mint gives a view in the state of the detector's phase, and no view in
    // the other state.  A negative-compile fixture pins the mismatched case in
    // a constant evaluation.
    using crucible::iter_det_state::Building;
    using crucible::iter_det_state::Steady;
    using ::fixy::mint_view;

    IterationDetector d;
    CRUCIBLE_TEST_ASSERT(kTest, d.signature_len.get() == 0);
    {
        CRUCIBLE_TEST_ASSERT(kTest, mint_view<Steady>(d).is_none());
        auto building_view = mint_view<Building>(d).expect("a new detector builds its signature");
        CRUCIBLE_TEST_ASSERT(kTest, &building_view.carrier() == &d);
        CRUCIBLE_TEST_ASSERT(kTest, building_view->signature_len.get() == 0);
    }

    const ::fixy::FixedArray<SchemaHash, 5> sig{H(11), H(22), H(33), H(44), H(55)};
    for (auto h : sig)
        (void)d.check(kAlloc, h);
    CRUCIBLE_TEST_ASSERT(kTest, d.signature_len.get() == K);
    {
        CRUCIBLE_TEST_ASSERT(kTest, mint_view<Building>(d).is_none());
        auto steady_view = mint_view<Steady>(d).expect("K ops complete the signature");
        CRUCIBLE_TEST_ASSERT(kTest, &steady_view.carrier() == &d);
        CRUCIBLE_TEST_ASSERT(kTest, steady_view->signature_len.get() == K);
    }

    d.reset();
    CRUCIBLE_TEST_ASSERT(kTest, d.signature_len.get() == 0);
    {
        auto rebuilt_view = mint_view<Building>(d).expect("a reset detector builds its signature");
        CRUCIBLE_TEST_ASSERT(kTest, &rebuilt_view.carrier() == &d);
        CRUCIBLE_TEST_ASSERT(kTest, rebuilt_view->signature_len.get() == 0);
    }
    ::fixy::check::pass(kTest, "  test_typestate_witness:          PASSED\n");
}

}  // namespace

int main() {
    test_signature_build_requires_K_ops();
    test_boundary_needs_two_equal_iterations();
    test_unequal_iterations_do_not_fire();
    test_broken_period_is_refuted();
    test_sub_period_signature_mlp_aten_level();
    test_repeated_layers_recorded_mlp();
    test_forward_marks_cut_the_iterations();
    test_a_mark_with_a_repeated_window_names_no_phase();
    test_step_marks_cut_three_equal_layers();
    test_two_step_marks_in_one_iteration();
    test_gradient_accumulation_cuts_at_the_step();
    test_marked_iterations_of_other_lengths();
    test_a_source_that_stops_falls_back();
    test_the_search_after_the_marks_knows_the_history();
    test_a_mark_at_a_later_copy_names_no_phase();
    test_a_restart_keeps_the_source_of_marks();
    test_exits_cut_the_forwards();
    test_exits_cut_short_forwards();
    test_exits_compare_forwards_of_one_model();
    test_a_mark_after_an_exit_keeps_the_owner();
    test_a_broken_forward_and_a_lost_mark_join_nothing();
    test_forwards_with_no_exit_go_on_to_the_next_entry();
    test_iteration_marks_are_stronger_than_exits();
    test_a_restart_inside_a_forward_gives_no_iteration();
    test_refuted_period_survives_divergence_restart();
    test_divergence_after_a_second_period_refutes_nothing();
    test_gap_in_the_recording_does_not_refute();
    test_short_periods();
    test_random_bodies_settle_on_true_period();
    test_divergence_refutes_a_power_body_and_one_longer_power_is_its_fallback();
    test_a_second_divergence_at_the_same_op_leaves_no_period_until_reset();
    test_a_divergence_of_the_fallback_at_another_op_gives_back_the_true_period();
    test_two_events_that_repeat_at_two_ops_stop_after_the_lifts();
    test_a_run_of_equal_groups_gives_at_most_two_periods();
    test_power_of_a_short_root_has_a_unique_phase();
    test_equal_groups_replay_through_the_foreground();
    test_two_runs_with_two_tails_settle_within_the_lifts();
    test_a_period_holds_only_with_a_full_window();
    test_a_run_of_opaque_ops_gives_no_period();
    test_reset_clears_everything();
    test_each_op_makes_at_most_one_chunk_and_one_bucket();
    test_a_full_history_stays_inside_its_bounds();
    test_a_reset_after_marks_starts_the_search();
    test_the_table_holds_no_bucket_outside_the_search();
    test_typestate_witness_minting();
    ::fixy::check::pass(kTest, "test_iteration_detector: 41 groups, all passed\n");
    return 0;
}
