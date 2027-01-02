// A loop that switches to a program with the same ops on other storages.
//
// The guard of an op holds no storage, so each op of the second program matches the region
// of the first one.  The replay compares the storage of each external read
// (crucible/ExternalStorages.h).
//
//   one to two  two ops read one buffer, and then two buffers: one divergence, and then the
//               region of the second program
//   two to one  the region only reads the two buffers, so it serves the second program too
//   write       the second program reads the buffer that an op writes, before the write or
//               after it: one divergence, and then another region.  The op tells the write
//               in its schema, or the schema is a silent writer (kSilentWriterSchemas), or
//               the op is opaque.  With no write there is no divergence
//   marks       each of these cases runs with the marks of an optimizer too
//   period      the region of the second program comes as fast as the one of a program with
//               another count of ops, and it holds one iteration
//   cache       two regions of the first storages in the cache do not take the loop in turns
//   batches     a batch with a new storage in each iteration, and two batches that trade
//               their storages, make no divergence
//   live pool   a second buffer finds a live result in the pool: the pool ends with its region.
//               Then two regions of the second program take turns, and each switch moves the
//               live result inside the one block and binds the storages of its own iteration

#include <crucible/Vigil.h>

#include <crucible/MerkleDag.h>
#include <crucible/OpFlags.h>
#include <crucible/PoolAllocator.h>
#include <crucible/ReplayEngine.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include "vigil_harness.h"

#include <cstdint>

namespace {

using crucible::ContentHash;
using crucible::SyntheticAddress;
using crucible::TensorMeta;
using crucible::TraceRing;
using crucible::Vigil;
using ::fixy::check::pass;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The tensors that live across the iterations.
enum class Kept : std::uint64_t {
    parameter = 1,
    first_buffer = 2,
    second_buffer = 3,
    written_buffer = 4,
};

// The op between the two reads of a buffer.  It reads written_buffer, apart from the opaque
// op, which has no record.
enum class MiddleOp : std::uint8_t {
    reads,
    writes,
    writes_silently,
    is_opaque,
};

// The storages of the two batches of an iteration.
enum class Batches : std::uint8_t {
    are_fresh,
    trade_places,
};

// Whether the front end marks the first op after the step of an optimizer.
enum class StepMarks : std::uint8_t {
    none,
    each_iteration,
};
constexpr ::fixy::FixedArray<StepMarks, 2> kEachMarks{StepMarks::none, StepMarks::each_iteration};

// The ops after a divergence are a large part of an iteration.
constexpr std::uint32_t kOps = 24;
constexpr std::uint32_t kMiddle = 4;

// The last op of an iteration, which a program can take turns with.
enum class LastOp : std::uint8_t {
    usual,
    other,
    // An op of its own that reads the first batch again.
    reads_batch,
};

// The elements of each tensor of a loop.
enum class TensorSize : std::int64_t {
    small = 16,
    // A switch of region moves a live result of this size inside the pool.
    large = 4096,
};

// The program of one iteration: the buffer that the op before the middle op reads, the one
// that the op after it reads, and the count of the ops.
struct Program final {
    Kept before = Kept::first_buffer;
    Kept after = Kept::second_buffer;
    std::uint32_t ops = kOps;
    LastOp last = LastOp::usual;
};

constexpr Program kTwoBuffers{};
constexpr Program kOneBuffer{.after = Kept::first_buffer};
constexpr Program kReadsAfterTheWrite{.after = Kept::written_buffer};
constexpr Program kReadsBeforeTheWrite{.before = Kept::written_buffer};
constexpr Program kMoreOps{.ops = kOps + 1};
constexpr Program kOneBufferOtherLast{.after = Kept::first_buffer, .last = LastOp::other};
constexpr Program kTwoBuffersBatchLast{.last = LastOp::reads_batch};

// The iterations after which a loop of one program replays.
constexpr std::uint32_t kWarmup = 12;

[[nodiscard]] TensorMeta meta_at(std::uint64_t address, TensorSize size) noexcept {
    TensorMeta meta{};
    meta.set_shape(crucible::vector_tensor_shape(crucible::tensor_dim(::fixy::bit_cast<std::int64_t>(size))));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.layout = crucible::Layout::Strided;
    meta.data_ptr = crucible::mint_synthetic_data_ptr(SyntheticAddress{address});
    return meta;
}

// The address of the first byte of the storage of a tensor.
[[nodiscard]] ::fixy::Option<::fixy::RunAddress> address_of_storage(TensorMeta const& meta) noexcept {
    for (crucible::TensorData const data : crucible::storage_address(meta))
        return ::fixy::some(data.address());
    return ::fixy::none;
}

class Loop final {
public:
    Loop(MiddleOp middle, StepMarks marks, Batches batches = Batches::are_fresh,
         TensorSize size = TensorSize::small) noexcept
        : middle_{middle}, marks_{marks}, batches_{batches}, size_{size} {}

    // Runs one iteration, and gives how many of its ops replayed.
    std::uint32_t run(Program const& program) noexcept {
        std::uint32_t const replayed = run_ops(program, 0, program.ops);
        end_iteration();
        return replayed;
    }

    // Runs the ops of an iteration from first up to end, and gives how many of them replayed.
    std::uint32_t run_ops(Program const& program, std::uint32_t first, std::uint32_t end) noexcept {
        std::uint32_t replayed = 0;
        for (std::uint32_t position = first; position < end; ++position) {
            (void)vigil_.take_entry_marks(vigil_.mint_producer_context());
            replayed += give(program, position).is_compiled() ? 1u : 0u;
        }
        return replayed;
    }

    void end_iteration() noexcept {
        if (marks_ == StepMarks::each_iteration) vigil_.mark_iteration_entry(vigil_.mint_producer_context());
        CRUCIBLE_TEST_ASSERT(kTest, vigil_.flush(kTest).is_ok());
        ++iteration_;
    }

    // Runs iterations of the program up to the first one whose ops all replay, and gives
    // their count.
    [[nodiscard]] std::uint32_t run_until_replay(Program const& program) noexcept {
        std::uint32_t iterations = 1;
        while (run(program) != program.ops) {
            CRUCIBLE_TEST_ASSERT(kTest, iterations < 64 && "the loop replays");
            ++iterations;
        }
        return iterations;
    }

    [[nodiscard]] std::uint64_t divergences() const noexcept { return vigil_.diverged_count(); }

    [[nodiscard]] ContentHash region() const noexcept {
        return vigil_.context()
            .with_active_region([](crucible::RegionNode const& region) noexcept { return region.content_hash; })
            .expect("the loop replays a region");
    }

    [[nodiscard]] std::uint32_t region_ops() const noexcept {
        return vigil_.context()
            .with_active_region([](crucible::RegionNode const& region) noexcept { return region.num_ops(); })
            .expect("the loop replays a region");
    }

    // The address that the replay gives for the second input of the op that replayed last.
    // The first question of a replay takes the block of the pool.
    [[nodiscard]] ::fixy::Option<::fixy::RunAddress> second_input() noexcept {
        return vigil_.resolve_slot_address(vigil_.mint_producer_context(), crucible::InputPosition{1})
            .expect("the loop replayed an op with two inputs");
    }

    // The address of the storage that the op at position reads as its second input.
    [[nodiscard]] ::fixy::Option<::fixy::RunAddress> live_second_input(Program const& program,
                                                                       std::uint32_t position) const noexcept {
        Metas const metas = metas_of(program, position);
        return address_of_storage(metas.at(::fixy::index<1>()));
    }

    [[nodiscard]] bool has_pool() const noexcept { return vigil_.context().pool().is_backed(); }

    // The address of the first byte of the pool.
    [[nodiscard]] auto pool() noexcept {
        auto const backed =
            vigil_.context().pool().mint_backed_view(vigil_.mint_producer_context()).expect("the pool has its block");
        return ::foundation::core::address_of(
            vigil_.context().pool().bytes(backed).get(0).expect("the pool has a byte"));
    }

    // The slots of the pool that hold a result of an op before position for the op there or a
    // later one.
    [[nodiscard]] std::uint32_t live_results(std::uint32_t position) const noexcept {
        return vigil_.context()
            .with_active_region([position](crucible::RegionNode const& region) noexcept {
                std::uint32_t live = 0;
                for (crucible::TensorSlot const& slot : region.plan.expect("the region has a plan")->slots.view()) {
                    bool const is_live =
                        !slot.is_external && slot.birth_op.raw() < position && slot.death_op.raw() >= position;
                    live += is_live ? 1u : 0u;
                }
                return live;
            })
            .expect("the loop replays a region");
    }

private:
    using Metas = ::fixy::FixedArray<TensorMeta, 3>;

    // The place of the first batch past the results of an iteration.
    static constexpr std::uint32_t kFirstBatch = 32;

    [[nodiscard]] TensorMeta meta_of(Kept kept) const noexcept {
        return meta_at(::fixy::bit_cast<std::uint64_t>(kept) << 16, size_);
    }

    [[nodiscard]] TensorMeta result_of(std::uint32_t position) const noexcept {
        return meta_at(((iteration_ + 1) << 32) + ((std::uint64_t{position} + 1) << 16), size_);
    }

    [[nodiscard]] TensorMeta batch(std::uint32_t number) const noexcept {
        if (batches_ == Batches::are_fresh) return result_of(kFirstBatch + number);
        return meta_at((std::uint64_t{16} + (number + iteration_) % 2) << 16, size_);
    }

    // The two inputs of an op and its output.
    [[nodiscard]] Metas metas_of(Program const& program, std::uint32_t position) const noexcept {
        if (position == 0) return Metas{batch(0), meta_of(Kept::parameter), result_of(0)};
        if (position == 1) return Metas{result_of(0), batch(1), result_of(1)};
        if (position == kMiddle - 1)
            return Metas{result_of(position - 1), meta_of(program.before), result_of(position)};
        if (position == kMiddle) {
            TensorMeta const target = meta_of(Kept::written_buffer);
            return Metas{target, result_of(position - 1), middle_ == MiddleOp::reads ? result_of(position) : target};
        }
        if (position == kMiddle + 1) return Metas{result_of(0), meta_of(program.after), result_of(position)};
        if (position + 1 == program.ops && program.last == LastOp::reads_batch)
            return Metas{result_of(position - 1), batch(0), result_of(position)};
        return Metas{result_of(position - 1), meta_of(Kept::parameter), result_of(position)};
    }

    [[nodiscard]] crucible::DispatchResult give(Program const& program, std::uint32_t position) noexcept {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x7000 + std::uint64_t{position}};
        entry.shape_hash = crucible::ShapeHash{0x700};
        entry.num_inputs = 2;
        entry.num_outputs = 1;
        if (position + 1 == program.ops && program.last == LastOp::other)
            entry.schema_hash = crucible::SchemaHash{0x7FFF};
        if (position + 1 == program.ops && program.last == LastOp::reads_batch)
            entry.schema_hash = crucible::SchemaHash{0x7FFE};
        if (position == kMiddle) {
            if (middle_ == MiddleOp::writes) entry.op_flags = entry.op_flags.with_mutable();
            if (middle_ == MiddleOp::writes_silently)
                entry.schema_hash = crucible::kSilentWriterSchemas.at(::fixy::index<0>());
            if (middle_ == MiddleOp::is_opaque) {
                entry.schema_hash = crucible::kOpaqueOpSchema;
                entry.num_inputs = 0;
                entry.num_outputs = 0;
                return crucible::test::dispatch_synthetic(vigil_, entry, Metas{}, 0);
            }
        }
        return crucible::test::dispatch_synthetic(vigil_, entry, metas_of(program, position), 3);
    }

    Vigil vigil_ = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    std::uint64_t iteration_ = 0;
    MiddleOp middle_;
    StepMarks marks_;
    Batches batches_;
    TensorSize size_;
};

enum class Outcome : std::uint8_t {
    // The region of the first program serves the second one.
    keeps_its_region,
    // One divergence, and then a region of the second program.
    takes_another_region,
};

void check_switch_with(StepMarks marks, MiddleOp middle, Program const& from, Program const& to,
                       Outcome expected) noexcept {
    Loop loop{middle, marks};
    (void)loop.run_until_replay(from);
    for (std::uint32_t iteration = 0; iteration < kWarmup; ++iteration)
        CRUCIBLE_TEST_ASSERT(kTest, loop.run(from) == from.ops);
    CRUCIBLE_TEST_ASSERT(kTest, loop.divergences() == 0);
    ContentHash const first = loop.region();

    std::uint32_t const replayed = loop.run(to);
    CRUCIBLE_TEST_ASSERT(kTest, (replayed == to.ops) == (expected == Outcome::keeps_its_region));
    CRUCIBLE_TEST_ASSERT(kTest, loop.divergences() == (expected == Outcome::keeps_its_region ? 0u : 1u));
    (void)loop.run_until_replay(to);
    for (std::uint32_t iteration = 0; iteration < kWarmup; ++iteration)
        CRUCIBLE_TEST_ASSERT(kTest, loop.run(to) == to.ops);
    CRUCIBLE_TEST_ASSERT(kTest, loop.divergences() == (expected == Outcome::keeps_its_region ? 0u : 1u));
    CRUCIBLE_TEST_ASSERT(kTest, (loop.region() == first) == (expected == Outcome::keeps_its_region));
    CRUCIBLE_TEST_ASSERT(kTest, loop.region_ops() == to.ops);
}

// With the marks of an optimizer, the pipeline must not join the ops before a divergence with
// the ones after it, and the rest of that iteration is no iteration.
void check_switch(MiddleOp middle, Program const& from, Program const& to, Outcome expected) noexcept {
    for (StepMarks const marks : kEachMarks)
        check_switch_with(marks, middle, from, to, expected);
}

void test_one_to_two() {
    for (MiddleOp const middle : ::fixy::FixedArray<MiddleOp, 4>{MiddleOp::reads, MiddleOp::writes,
                                                                 MiddleOp::writes_silently, MiddleOp::is_opaque})
        check_switch(middle, kOneBuffer, kTwoBuffers, Outcome::takes_another_region);
    pass(kTest, "  a second buffer in the place of the first one gets a region of its own\n");
}

void test_two_to_one() {
    for (MiddleOp const middle :
         ::fixy::FixedArray<MiddleOp, 3>{MiddleOp::reads, MiddleOp::writes, MiddleOp::writes_silently})
        check_switch(middle, kTwoBuffers, kOneBuffer, Outcome::keeps_its_region);
    // An opaque op can write each of the two buffers.
    check_switch(MiddleOp::is_opaque, kTwoBuffers, kOneBuffer, Outcome::takes_another_region);
    pass(kTest, "  one buffer in the place of two keeps the region that only reads them\n");
}

void test_write() {
    for (Program const& to : ::fixy::FixedArray<Program, 2>{kReadsAfterTheWrite, kReadsBeforeTheWrite}) {
        for (MiddleOp const middle : ::fixy::FixedArray<MiddleOp, 2>{MiddleOp::writes, MiddleOp::writes_silently})
            check_switch(middle, kTwoBuffers, to, Outcome::takes_another_region);
        check_switch(MiddleOp::reads, kTwoBuffers, to, Outcome::keeps_its_region);
    }
    pass(kTest, "  a read of the buffer that the region writes gets a region of its own\n");
}

// The divergence of a storage refutes no period: the ops of the second program have the
// period of the first one.
void test_period() {
    // The iterations from the change to the first replay of the second program.
    auto const count_to_replay = [](StepMarks marks, Program const& to) noexcept {
        Loop loop{MiddleOp::reads, marks};
        (void)loop.run_until_replay(kOneBuffer);
        (void)loop.run(kOneBuffer);
        std::uint32_t const iterations = loop.run_until_replay(to);
        CRUCIBLE_TEST_ASSERT(kTest, loop.region_ops() == to.ops);
        return iterations;
    };
    for (StepMarks const marks : kEachMarks)
        CRUCIBLE_TEST_ASSERT(kTest, count_to_replay(marks, kTwoBuffers) <= count_to_replay(marks, kMoreOps));
    pass(kTest, "  the region of the second program comes as fast as one with another count of ops\n");
}

// The cache holds the regions of two programs that differ in the last op.  Then the loop
// reads a second buffer.  The two old regions have the same ops up to that read, and the
// last op fits one of them.  So a switch from one to the other at each divergence would
// replay each op, and the loop would never get a region of its own.
void test_two_regions_in_the_cache() {
    Loop loop{MiddleOp::reads, StepMarks::none};
    (void)loop.run_until_replay(kOneBuffer);
    ContentHash const old_first = loop.region();
    (void)loop.run_until_replay(kOneBufferOtherLast);
    ContentHash const old_second = loop.region();
    CRUCIBLE_TEST_ASSERT(kTest, old_second != old_first);
    // The last op leaves the second region, and the first one comes out of the cache.
    CRUCIBLE_TEST_ASSERT(kTest, loop.run(kOneBuffer) == kOneBuffer.ops && loop.region() == old_first);

    std::uint64_t const divergences = loop.divergences();
    (void)loop.run_until_replay(kTwoBuffers);
    for (std::uint32_t iteration = 0; iteration < kWarmup; ++iteration)
        CRUCIBLE_TEST_ASSERT(kTest, loop.run(kTwoBuffers) == kTwoBuffers.ops);
    CRUCIBLE_TEST_ASSERT(kTest, loop.divergences() == divergences + 1);
    CRUCIBLE_TEST_ASSERT(kTest, loop.region() != old_first && loop.region() != old_second);
    pass(kTest, "  two old regions of the cache do not hand the loop to each other\n");
}

void test_batches() {
    for (Batches const batches : ::fixy::FixedArray<Batches, 2>{Batches::are_fresh, Batches::trade_places}) {
        Loop loop{MiddleOp::writes, StepMarks::each_iteration, batches};
        (void)loop.run_until_replay(kTwoBuffers);
        for (std::uint32_t iteration = 0; iteration < 8 * kWarmup; ++iteration)
            CRUCIBLE_TEST_ASSERT(kTest, loop.run(kTwoBuffers) == kTwoBuffers.ops);
        CRUCIBLE_TEST_ASSERT(kTest, loop.divergences() == 0);
    }
    pass(kTest, "  a batch with another storage makes no divergence\n");
}

// The op that reads a second buffer finds results of its iteration in the pool.  Its region
// leaves the cache, the pool ends, and the loop records.  Two regions of the second program then
// take turns at the last op.  Each switch moves the result that the last op reads inside the one
// block.  The second input of that op is the parameter, or the batch of the iteration, which the
// first op read before the switch.
void test_live_pool() {
    Loop loop{MiddleOp::reads, StepMarks::none, Batches::are_fresh, TensorSize::large};
    (void)loop.run_until_replay(kOneBuffer);

    constexpr std::uint32_t kSecondBuffer = kMiddle + 1;
    std::uint64_t const before_the_storage = loop.divergences();
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_ops(kOneBuffer, 0, kSecondBuffer) == kSecondBuffer);
    CRUCIBLE_TEST_ASSERT(kTest, loop.second_input().is_some() && loop.has_pool());
    CRUCIBLE_TEST_ASSERT(kTest, loop.live_results(kSecondBuffer) != 0);
    CRUCIBLE_TEST_ASSERT(kTest, loop.run_ops(kTwoBuffers, kSecondBuffer, kTwoBuffers.ops) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, loop.divergences() == before_the_storage + 1 && !loop.has_pool());
    loop.end_iteration();

    // The record starts after the op that left the region, so the first region of the second
    // program starts there.  A change of the last op gives a region from the first op on, and
    // only two such regions have the same op at each position.
    (void)loop.run_until_replay(kTwoBuffers);
    (void)loop.run_until_replay(kTwoBuffersBatchLast);
    ContentHash const batch_last = loop.region();
    (void)loop.run_until_replay(kTwoBuffers);
    ContentHash const usual = loop.region();
    CRUCIBLE_TEST_ASSERT(kTest, usual != batch_last);

    std::uint64_t const before_the_turns = loop.divergences();
    constexpr std::uint32_t kLast = kOps - 1;
    for (std::uint32_t turn = 0; turn < 6; ++turn) {
        bool const is_usual = turn % 2 == 1;
        Program const& program = is_usual ? kTwoBuffers : kTwoBuffersBatchLast;
        CRUCIBLE_TEST_ASSERT(kTest, loop.run_ops(program, 0, kLast) == kLast);
        CRUCIBLE_TEST_ASSERT(kTest, loop.second_input() == loop.live_second_input(program, kLast - 1));
        auto const block = loop.pool();
        CRUCIBLE_TEST_ASSERT(kTest, loop.live_results(kLast) == 1);

        CRUCIBLE_TEST_ASSERT(kTest, loop.run_ops(program, kLast, kOps) == 1);
        CRUCIBLE_TEST_ASSERT(kTest, loop.divergences() == before_the_turns + turn + 1);
        CRUCIBLE_TEST_ASSERT(kTest, loop.region() == (is_usual ? usual : batch_last));
        CRUCIBLE_TEST_ASSERT(kTest, loop.pool() == block && "the live result moved inside the block");
        CRUCIBLE_TEST_ASSERT(kTest, loop.second_input() == loop.live_second_input(program, kLast));
        loop.end_iteration();
    }
    pass(kTest, "  a live pool ends with a storage of another program, and moves between its regions\n");
}

}  // namespace

int main() {
    test_one_to_two();
    test_two_to_one();
    test_write();
    test_period();
    test_two_regions_in_the_cache();
    test_batches();
    test_live_pool();
    return 0;
}
