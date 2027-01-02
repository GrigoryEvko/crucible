// Tests of the compare of each tensor of a replay with its region
// (crucible/ResultStorages.h).
//
//   held       a read of the result of another op is another program
//   result     a result in the storage of an input, of another result or of an
//              earlier parameter is another program, and so is a new storage
//              where the region gives back an input
//   outside    an external tensor in the storage of a result of the iteration is
//              another program, and one in a result of the iteration before is not
//   nested     an op inside another one writes the result of the outer op, and the
//              outer op makes its block first
//   end        the generations start again after the end of their count
//   unnamed    storages with no known generation compare by their addresses
//   names      a slot whose storage gets a known generation has no address
//   middle     a start in the middle of an iteration takes the storages of the ops
//              before it
//   records    an op with fewer tensors than its entry is another program
//   stop       an op after another program in one iteration ends the process
//   model      random programs agree with a model that compares each pair of tensors

#include <crucible/ResultStorages.h>

#include <crucible/MerkleDag.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "entry_arrays.h"
#include "foundation/philox_stream.h"
#include "test_harness.h"

#include <cstddef>
#include <cstdint>

namespace {

using crucible::AllocationCount;
using crucible::AllocatorEpoch;
using crucible::DagArena;
using crucible::DagRef;
using crucible::OpIndex;
using crucible::RegionNode;
using crucible::ResultStorages;
using crucible::SlotId;
using crucible::StorageGeneration;
using crucible::TensorMeta;
using crucible::TensorSlot;
using crucible::TraceEntry;
using crucible::test::PhiloxStream;
using ::fixy::check::pass;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

constexpr std::size_t kMostInputs = 4;
constexpr std::size_t kMostOutputs = 2;
constexpr std::size_t kMostRecords = kMostInputs + kMostOutputs;
constexpr std::size_t kMostOps = 16;
constexpr std::size_t kMostSlots = 60;

// One op of a region by the numbers of its slots.
struct ProgramOp {
    ::fixy::FixedList<std::uint32_t, kMostInputs> inputs{};
    ::fixy::FixedList<std::uint32_t, kMostOutputs> outputs{};
};

struct Program {
    ::fixy::FixedList<ProgramOp, kMostOps> ops{};
    // True for each slot of a tensor from outside the region.
    ::fixy::FixedList<bool, kMostSlots> is_external{};
};

template <std::size_t Capacity, class... Slots>
[[nodiscard]] ::fixy::FixedList<std::uint32_t, Capacity> list_of(Slots... slots) noexcept {
    ::fixy::FixedList<std::uint32_t, Capacity> list{};
    ((void)list.append(::fixy::narrow<std::uint32_t>(slots).expect("a slot has no negative number"))
         .expect("the list has room for the slots of an op"),
     ...);
    return list;
}
template <class... Slots>
[[nodiscard]] auto reads(Slots... slots) noexcept {
    return list_of<kMostInputs>(slots...);
}
template <class... Slots>
[[nodiscard]] auto writes(Slots... slots) noexcept {
    return list_of<kMostOutputs>(slots...);
}

// A program of the ops, whose slots from first_external on are external.
template <class... Ops>
[[nodiscard]] Program program_of(std::uint32_t slots, std::uint32_t first_external, Ops const&... ops) noexcept {
    Program program{};
    ((void)program.ops.append(ops).expect("a program of a test has few ops"), ...);
    for (std::uint32_t slot = 0; slot < slots; ++slot)
        (void)program.is_external.append(slot >= first_external).expect("a program of a test has few slots");
    return program;
}

// The storage of one live tensor: a data block with its generation, or an address alone.
struct Block {
    std::uint64_t address = 0;
    StorageGeneration generation{};
    [[maybe_unused]] std::uint32_t pad = 0;

    [[nodiscard]] bool is_one_with(Block const& other) const noexcept {
        if (generation.is_known() != other.generation.is_known()) return false;
        return generation.is_known() ? generation == other.generation : address == other.address;
    }
};
[[nodiscard]] Block known(std::uint32_t count) noexcept {
    // Two blocks with two counts can have one address, when the first one ended.
    return Block{.address = 0x10000 + (count % 64) * 64,
                 .generation = StorageGeneration::known(AllocationCount{count}),
                 .pad = 0};
}
[[nodiscard]] Block unnamed(std::uint32_t number, std::uint32_t epoch = 1) noexcept {
    return Block{.address = 0x10000 + std::uint64_t{number} * 64,
                 .generation = StorageGeneration::unknown(AllocatorEpoch{epoch}),
                 .pad = 0};
}

// A tensor in the block, or a tensor with no address for an empty block.
[[nodiscard]] TensorMeta tensor_in(Block const& block) noexcept {
    TensorMeta tensor{};
    if (block.address == 0) return tensor;
    tensor.data_ptr = crucible::mint_synthetic_data_ptr(crucible::SyntheticAddress{block.address});
    tensor.storage_generation = block.generation;
    return tensor;
}

// The region of the program, in the arena.
[[nodiscard]] DagRef<RegionNode> build_region(::fixy::BumpArena<DagArena>& arena, Program const& program) noexcept {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    return ::foundation::core::with_arena_frame(arena, [alloc, &program](auto& frame) noexcept {
        auto ops = frame.template build_array<TraceEntry>(alloc, ::fixy::ElementCount{program.ops.size()},
                                                          [](::fixy::RunStart) noexcept { return TraceEntry{}; });
        auto const run_of = [alloc, &frame](::fixy::View<std::uint32_t const> slots) noexcept {
            return frame.template build_array<SlotId>(
                alloc, ::fixy::ElementCount{slots.size()}, [slots](::fixy::RunStart at) noexcept {
                    return SlotId{*slots.get(at.value().raw()).expect("a position is below the count of the slots")};
                });
        };
        std::size_t position = 0;
        for (ProgramOp const& op : program.ops.view()) {
            auto const held = crucible::hold_op(ops, position);
            crucible::test::set_input_slots(alloc, frame, held, run_of(op.inputs.view()));
            crucible::test::set_output_slots(alloc, frame, held, run_of(op.outputs.view()));
            ++position;
        }
        auto const region = crucible::mint_dag_node<RegionNode>(alloc, frame);
        frame.store(region, &RegionNode::ops, ops);
        return region.weaken();
    });
}

// A replay of the region of a program.
class Replay final {
public:
    explicit Replay(Program const& program, std::uint32_t resume_op = 0) noexcept { start(program, resume_op); }

    void start(Program const& program, std::uint32_t resume_op) noexcept {
        auto const alloc = ::foundation::effects::testing::test().alloc;
        ::fixy::BumpArena<DagArena> arena =
            ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, std::size_t>{1U << 16});
        ::fixy::FixedList<TensorSlot, kMostSlots> slots{};
        for (bool const is_external : program.is_external.view()) {
            TensorSlot slot{};
            slot.is_external = is_external;
            (void)slots.append(slot).expect("the list has room for each slot of a program");
        }
        // The storages keep the slots of the region, and nothing of its arena.
        storages_.start(alloc, *build_region(arena, program), slots.view(), OpIndex{resume_op});
    }

    // One live op with the storage of each of its tensors, the inputs first: true when it
    // agrees with the region.  The first op starts an iteration.
    [[nodiscard]] bool run_op(std::uint32_t op, std::uint32_t inputs, ::fixy::View<Block const> blocks) noexcept {
        if (op == 0) storages_.start_iteration();
        crucible::TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{1};
        entry.num_inputs = ::fixy::narrow<std::uint16_t>(inputs).expect("an op of a test has few inputs");
        entry.num_outputs =
            ::fixy::narrow<std::uint16_t>(blocks.size() - inputs).expect("an op of a test has few outputs");
        ::fixy::FixedArray<TensorMeta, kMostRecords> tensors{};
        std::uint32_t count = 0;
        for (Block const& block : blocks) {
            tensors.set(::fixy::Index<kMostRecords>::check(count).expect("an op has few tensors"), tensor_in(block));
            ++count;
        }
        return crucible::test::with_synthetic_op(entry, tensors, count, [this, op](crucible::ValidatedOp const& live) {
            return storages_.agrees(OpIndex{op}, live);
        });
    }

    // The same with the blocks of the inputs and of the outputs in two lists.
    using BlockList = ::fixy::FixedList<Block, kMostRecords>;
    [[nodiscard]] bool run_op(std::uint32_t op, BlockList const& inputs, BlockList const& outputs) noexcept {
        BlockList blocks = inputs;
        for (Block const& block : outputs.view())
            (void)blocks.append(block).expect("an op has few tensors");
        return run_op(op, ::fixy::narrow<std::uint32_t>(inputs.size()).expect("an op has few inputs"), blocks.view());
    }

private:
    ResultStorages storages_{};
};

template <class... Live>
[[nodiscard]] Replay::BlockList in(Live const&... blocks) noexcept {
    Replay::BlockList list{};
    ((void)list.append(blocks).expect("an op has few tensors"), ...);
    return list;
}

void test_held() {
    // Two ops make one result each, and the third op reads the first result.
    Program const program =
        program_of(3, 3, ProgramOp{reads(), writes(0)}, ProgramOp{reads(), writes(1)}, ProgramOp{reads(0), writes(2)});
    Replay replay{program};
    for (std::uint32_t iteration = 0; iteration < 3; ++iteration) {
        std::uint32_t const block = 10 * iteration;
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(), in(known(block + 1))));
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(), in(known(block + 2))));
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(2, in(known(block + 1)), in(known(block + 3))));
    }
    // The live program reads the second result, whose sizes are the same.
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(), in(known(41))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(), in(known(42))));
    CRUCIBLE_TEST_ASSERT(kTest, !replay.run_op(2, in(known(42)), in(known(43))));
    pass(kTest, "  a read of the result of another op is another program\n");
}

void test_result() {
    // The first op reads a parameter.  The region makes a new storage in each op.
    Program const makes = program_of(4, 3, ProgramOp{reads(3), writes(0)}, ProgramOp{reads(0), writes(1)},
                                     ProgramOp{reads(1), writes(2)});
    Block const parameter = known(1);
    // The third op gives back its input, an earlier result, the parameter, or a new storage.
    struct Case {
        Block live{};
        bool is_expected = false;
    };
    for (Case const& one :
         ::fixy::FixedArray<Case, 5>{Case{known(12), false}, Case{known(11), false}, Case{parameter, false},
                                     Case{known(13), true}, Case{known(2), true}}) {
        Replay replay{makes};
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(parameter), in(known(11))));
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(known(11)), in(known(12))));
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(2, in(known(12)), in(one.live)) == one.is_expected);
    }
    // The second op of this region gives back its input, as an op in place does.
    Program const gives_back = program_of(3, 2, ProgramOp{reads(2), writes(0)}, ProgramOp{reads(0), writes(0)},
                                          ProgramOp{reads(0), writes(1)});
    Replay replay{gives_back};
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(parameter), in(known(11))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(known(11)), in(known(11))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(2, in(known(11)), in(known(12))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(parameter), in(known(21))));
    CRUCIBLE_TEST_ASSERT(kTest, !replay.run_op(1, in(known(21)), in(known(22))));
    // Two results of one op are two storages.
    Program const two_results = program_of(3, 2, ProgramOp{reads(2), writes(0, 1)});
    Replay pair{two_results};
    CRUCIBLE_TEST_ASSERT(kTest, pair.run_op(0, in(parameter), in(known(11), known(12))));
    CRUCIBLE_TEST_ASSERT(kTest, !pair.run_op(0, in(parameter), in(known(13), known(13))));
    pass(kTest, "  a result in an earlier storage of the iteration is another program\n");
}

void test_outside() {
    // The second op reads a batch.
    Program const program = program_of(3, 2, ProgramOp{reads(), writes(0)}, ProgramOp{reads(0, 2), writes(1)});
    Replay replay{program};
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(), in(known(11))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(known(11), known(1)), in(known(12))));
    // The batch is a result of the iteration before, as a state that the program carries.
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(), in(known(21))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(known(21), known(12)), in(known(22))));
    // The batch is a result of this iteration.
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(), in(known(31))));
    CRUCIBLE_TEST_ASSERT(kTest, !replay.run_op(1, in(known(31), known(31)), in(known(32))));
    // The first op gives back the batch of the iteration before, and the second op reads it.
    Replay kept{program};
    CRUCIBLE_TEST_ASSERT(kTest, kept.run_op(0, in(), in(known(11))));
    CRUCIBLE_TEST_ASSERT(kTest, kept.run_op(1, in(known(11), known(1)), in(known(12))));
    CRUCIBLE_TEST_ASSERT(kTest, kept.run_op(0, in(), in(known(1))));
    CRUCIBLE_TEST_ASSERT(kTest, !kept.run_op(1, in(known(1), known(1)), in(known(22))));
    pass(kTest, "  an external tensor in a result of the iteration is another program\n");
}

void test_nested() {
    // The first op is a copy_ inside the second one: it writes the block of the outer op, which
    // then gives the block.  The third op makes its block before the op inside it makes one.
    Program const program =
        program_of(4, 3, ProgramOp{reads(0, 3), writes(0)}, ProgramOp{reads(3), writes(0)},
                   ProgramOp{reads(0), writes(1)}, ProgramOp{reads(0), writes(2)}, ProgramOp{reads(1, 2), writes()});
    Replay replay{program};
    Block const parameter = known(1);
    for (std::uint32_t iteration = 1; iteration < 4; ++iteration) {
        std::uint32_t const block = 10 * iteration;
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(known(block), parameter), in(known(block))));
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(parameter), in(known(block))));
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(2, in(known(block)), in(known(block + 2))));
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(3, in(known(block)), in(known(block + 1))));
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(4, in(known(block + 2), known(block + 1)), in()));
    }
    pass(kTest, "  an older block of an outer op agrees\n");
}

void test_end_of_the_count() {
    Program const program = program_of(4, 3, ProgramOp{reads(3), writes(0)}, ProgramOp{reads(0), writes(1)},
                                       ProgramOp{reads(1), writes(2)});
    constexpr std::uint32_t kLast = (std::uint32_t{1} << 31) - 1;
    Block const parameter = known(7);
    Replay replay{program};
    // The count ends between the first and the second op, and it starts again at one.
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(parameter), in(known(kLast))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(known(kLast)), in(known(1))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(2, in(known(1)), in(known(2))));
    for (std::uint32_t iteration = 1; iteration < 4; ++iteration) {
        std::uint32_t const block = 10 * iteration;
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(parameter), in(known(block + 1))));
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(known(block + 1)), in(known(block + 2))));
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(2, in(known(block + 2)), in(known(block + 3))));
    }
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(parameter), in(known(51))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(known(51)), in(known(52))));
    CRUCIBLE_TEST_ASSERT(kTest, !replay.run_op(2, in(known(52)), in(parameter)));

    // Two iterations fill the list with the last counts, and the third one gives each slot a
    // low count.  The list falls in the fourth one.  So it knows the fourth result, which is
    // older than the third, when the fifth one has the same storage.
    Program const results =
        program_of(5, 5, ProgramOp{reads(), writes(0)}, ProgramOp{reads(), writes(1)}, ProgramOp{reads(), writes(2)},
                   ProgramOp{reads(), writes(3)}, ProgramOp{reads(), writes(4)});
    Replay falling{results};
    for (std::uint32_t const first : ::fixy::FixedArray<std::uint32_t, 3>{kLast - 9, kLast - 4, 10}) {
        for (std::uint32_t op = 0; op < 5; ++op)
            CRUCIBLE_TEST_ASSERT(kTest, falling.run_op(op, in(), in(known(first + op))));
    }
    std::uint32_t op = 0;
    for (std::uint32_t const count : ::fixy::FixedArray<std::uint32_t, 4>{20, 22, 25, 24}) {
        CRUCIBLE_TEST_ASSERT(kTest, falling.run_op(op, in(), in(known(count))));
        ++op;
    }
    CRUCIBLE_TEST_ASSERT(kTest, !falling.run_op(op, in(), in(known(24))));
    pass(kTest, "  the generations start again after the end of their count\n");
}

void test_unnamed() {
    Program const program = program_of(4, 3, ProgramOp{reads(3), writes(0)}, ProgramOp{reads(0, 3), writes(1)},
                                       ProgramOp{reads(1), writes(2)});
    Replay replay{program};
    for (std::uint32_t epoch = 1; epoch < 4; ++epoch) {
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(unnamed(1, epoch)), in(unnamed(2, epoch))));
        // A new period of the allocator makes no other storage.
        CRUCIBLE_TEST_ASSERT(kTest,
                             replay.run_op(1, in(unnamed(2, epoch + 1), unnamed(1, epoch)), in(unnamed(3, epoch))));
        // The first result ended, and the third op takes its address.
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(2, in(unnamed(3, epoch)), in(unnamed(2, epoch))));
    }
    // A result in the storage of its input.
    CRUCIBLE_TEST_ASSERT(kTest, !replay.run_op(0, in(unnamed(1)), in(unnamed(1))));
    // A read of another storage, by its address and by its generation.
    for (Block const& other : ::fixy::FixedArray<Block, 2>{unnamed(1), known(2)}) {
        Replay reader{program};
        CRUCIBLE_TEST_ASSERT(kTest, reader.run_op(0, in(unnamed(1)), in(unnamed(2))));
        CRUCIBLE_TEST_ASSERT(kTest, !reader.run_op(1, in(other, unnamed(1)), in(unnamed(3))));
    }
    // An external tensor in the storage of a result of the iteration.
    Program const batch = program_of(3, 2, ProgramOp{reads(), writes(0)}, ProgramOp{reads(2), writes(1)});
    Replay loader{batch};
    CRUCIBLE_TEST_ASSERT(kTest, loader.run_op(0, in(), in(unnamed(1))));
    CRUCIBLE_TEST_ASSERT(kTest, loader.run_op(1, in(unnamed(2)), in(unnamed(3))));
    CRUCIBLE_TEST_ASSERT(kTest, loader.run_op(0, in(), in(unnamed(1))));
    CRUCIBLE_TEST_ASSERT(kTest, !loader.run_op(1, in(unnamed(1)), in(unnamed(3))));
    pass(kTest, "  storages with no known generation compare by their addresses\n");
}

// The storage of a slot has no known generation in one iteration and a known one in the next.
// The address of the first storage then belongs to no slot.
void test_change_of_names() {
    Block const parameter = known(1);
    Program const reader = program_of(3, 2, ProgramOp{reads(2), writes(0)}, ProgramOp{reads(0), writes(1)});
    Replay replay{reader};
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(parameter), in(unnamed(2))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(unnamed(2)), in(known(3))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(parameter), in(known(10))));
    // The live program reads a storage at the old address, and not the result.
    CRUCIBLE_TEST_ASSERT(kTest, !replay.run_op(1, in(unnamed(2)), in(known(11))));

    // A new batch takes the old address.  It is in no result of the iteration, which also has a
    // result with no known generation.
    Program const loader =
        program_of(4, 3, ProgramOp{reads(), writes(0)}, ProgramOp{reads(), writes(1)}, ProgramOp{reads(3), writes(2)});
    Replay batches{loader};
    CRUCIBLE_TEST_ASSERT(kTest, batches.run_op(0, in(), in(unnamed(2))));
    CRUCIBLE_TEST_ASSERT(kTest, batches.run_op(1, in(), in(unnamed(4))));
    CRUCIBLE_TEST_ASSERT(kTest, batches.run_op(2, in(parameter), in(known(3))));
    CRUCIBLE_TEST_ASSERT(kTest, batches.run_op(0, in(), in(known(10))));
    CRUCIBLE_TEST_ASSERT(kTest, batches.run_op(1, in(), in(unnamed(5))));
    CRUCIBLE_TEST_ASSERT(kTest, batches.run_op(2, in(unnamed(2)), in(known(11))));
    pass(kTest, "  the address of a storage that ended belongs to no slot\n");
}

void test_middle() {
    Program const program = program_of(5, 4, ProgramOp{reads(4), writes(0)}, ProgramOp{reads(0), writes(1)},
                                       ProgramOp{reads(0, 4), writes(2)}, ProgramOp{reads(0, 1, 2), writes(3)});
    Block const parameter = known(1);
    // The start passed the first two ops, so the third one gives the first slot its storage.
    Replay replay{program, 2};
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(2, in(known(11), parameter), in(known(13))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(3, in(known(11), known(12), known(13)), in(known(14))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(parameter), in(known(21))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(known(21)), in(known(22))));
    CRUCIBLE_TEST_ASSERT(kTest, !replay.run_op(2, in(known(22), parameter), in(known(23))));
    // The slot then keeps the storage.
    Replay keeps{program, 2};
    CRUCIBLE_TEST_ASSERT(kTest, keeps.run_op(2, in(known(11), parameter), in(known(13))));
    CRUCIBLE_TEST_ASSERT(kTest, !keeps.run_op(3, in(known(12), known(12), known(13)), in(known(14))));
    // A slot that the start passed holds no result of a later op.
    Replay later{program, 2};
    CRUCIBLE_TEST_ASSERT(kTest, later.run_op(2, in(known(11), parameter), in(known(13))));
    CRUCIBLE_TEST_ASSERT(kTest, !later.run_op(3, in(known(11), known(13), known(13)), in(known(14))));
    // A result after the start in the storage of an input, also of an external one.
    for (Block const& live : ::fixy::FixedArray<Block, 2>{known(11), parameter}) {
        Replay result{program, 2};
        CRUCIBLE_TEST_ASSERT(kTest, !result.run_op(2, in(known(11), parameter), in(live)));
    }
    pass(kTest, "  a start in the middle takes the storages of the ops before it\n");
}

void test_records() {
    Program const program = program_of(3, 2, ProgramOp{reads(2), writes(0, 1)});
    Replay replay{program};
    CRUCIBLE_TEST_ASSERT(kTest, !replay.run_op(0, in(known(1)), in(known(11))));
    // A tensor with no address, where the region has a slot.
    Program const reader = program_of(2, 1, ProgramOp{reads(1), writes(0)});
    for (Block const& live : ::fixy::FixedArray<Block, 2>{Block{}, known(1)}) {
        Replay one{reader};
        CRUCIBLE_TEST_ASSERT(kTest, one.run_op(0, in(live), in(known(11))) == live.generation.is_known());
        CRUCIBLE_TEST_ASSERT(kTest, !one.run_op(0, in(known(1)), in(Block{})));
    }
    pass(kTest, "  an op with fewer tensors is another program\n");
}

// After an op of another program, only the first op of an iteration can follow.
void test_stop() {
    Program const program = program_of(3, 2, ProgramOp{reads(2), writes(0)}, ProgramOp{reads(0), writes(1)});
    Replay replay{program};
    // The second op gives another storage than the one of the first result.
    auto const reach_another_program = [&replay] noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(known(1)), in(known(11))));
        CRUCIBLE_TEST_ASSERT(kTest, !replay.run_op(1, in(known(1)), in(known(12))));
    };
    reach_another_program();
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(0, in(known(1)), in(known(21))));
    CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(1, in(known(21)), in(known(22))));
    ::fixy::check::expect_dies(
        kTest,
        [&replay, &reach_another_program] noexcept {
            reach_another_program();
            static_cast<void>(replay.run_op(1, in(known(11)), in(known(12))));
        },
        ::fixy::TextView{"the entries of an op are in the list"});
    pass(kTest, "  an op after another program in the iteration ends the process\n");
}

// The model keeps the storage of each slot of one iteration, and it compares a live tensor with
// each of them.
enum class FirstUse : std::uint8_t {
    later,
    result,
    outside,
};

class Model final {
public:
    explicit Model(Program const& program) noexcept {
        ::fixy::FixedArray<bool, kMostSlots> is_seen{};
        for (ProgramOp const& op : program.ops.view()) {
            Tensors tensors{};
            auto const give = [&](std::uint32_t number, bool is_input) noexcept {
                Slot const slot = slot_of(number);
                bool const is_external = *program.is_external.view().get(number).expect("a slot of the program");
                bool const is_first = !is_seen.at(slot);
                is_seen.set(slot, true);
                FirstUse const first = is_input || is_external ? FirstUse::outside : FirstUse::result;
                if (is_first && first == FirstUse::result) is_result_.set(slot, true);
                (void)tensors
                    .append(Tensor{.slot = number,
                                   .use = is_first ? first : FirstUse::later,
                                   .is_compared = is_first || !is_external || !is_input})
                    .expect("an op has few tensors");
            };
            for (std::uint32_t const number : op.inputs.view())
                give(number, true);
            for (std::uint32_t const number : op.outputs.view())
                give(number, false);
            (void)ops_.append(tensors).expect("a program of a test has few ops");
        }
    }

    void start_iteration() noexcept { blocks_ = {}; }

    // True when the replay compares the tensor at the record of the op.
    [[nodiscard]] bool compares(std::uint32_t op, std::size_t record) const noexcept {
        return ops_.view().get(op).expect("an op of the program")->view().get(record).expect("a tensor")->is_compared;
    }

    // True when each tensor of the live op, the inputs first, agrees with the program.
    [[nodiscard]] bool agrees(std::uint32_t op, std::size_t inputs, ::fixy::View<Block const> live) noexcept {
        std::size_t record = 0;
        for (Tensor const& tensor : ops_.view().get(op).expect("an op of the program")->view()) {
            Block const block = *live.get(record).expect("the live op has each tensor");
            ++record;
            if (!tensor.is_compared) continue;
            Slot const slot = slot_of(tensor.slot);
            ::fixy::Option<Block> const held = blocks_.at(slot);
            bool const is_new = held.is_none() || tensor.use != FirstUse::later;
            bool const is_expected =
                tensor.use == FirstUse::result ? is_new_result_(block, live.window(0, inputs).expect("the inputs"))
                : is_new ? !is_held_(block, Holders::results)
                         : held.is_some_and([&block](Block const& one) noexcept { return one.is_one_with(block); });
            if (!is_expected) return false;
            blocks_.set(slot, ::fixy::some(block));
        }
        return true;
    }

private:
    using Slot = ::fixy::Index<kMostSlots>;
    struct Tensor {
        std::uint32_t slot = 0;
        FirstUse use = FirstUse::later;
        bool is_compared = false;
    };
    using Tensors = ::fixy::FixedList<Tensor, kMostRecords>;
    enum class Holders : std::uint8_t {
        all,
        results,
    };

    [[nodiscard]] static Slot slot_of(std::uint32_t number) noexcept {
        return Slot::check(number).expect("a program has few slots");
    }
    [[nodiscard]] bool is_held_(Block const& live, Holders holders) const noexcept {
        for (Slot const slot : ::fixy::IndexRange<kMostSlots>{}) {
            if (holders == Holders::results && !is_result_.at(slot)) continue;
            if (blocks_.at(slot).is_some_and([&live](Block const& held) noexcept { return held.is_one_with(live); }))
                return true;
        }
        return false;
    }
    // A block with no known generation can have the address of an ended one, so only the inputs
    // of its op count.
    [[nodiscard]] bool is_new_result_(Block const& live, ::fixy::View<Block const> inputs) const noexcept {
        for (Block const& input : inputs) {
            if (input.is_one_with(live)) return false;
        }
        return !live.generation.is_known() || !is_held_(live, Holders::all);
    }

    ::fixy::FixedList<Tensors, kMostOps> ops_{};
    // True for the slot of the result of an op of the program.
    ::fixy::FixedArray<bool, kMostSlots> is_result_{};
    // The block of each slot in this iteration.
    ::fixy::FixedArray<::fixy::Option<Block>, kMostSlots> blocks_{};
};

// A program whose ops read earlier slots and new external ones, and give back an input or make
// a result.
[[nodiscard]] Program make_program(PhiloxStream& random) noexcept {
    Program program{};
    auto const add_slot = [&program](bool is_external) noexcept {
        std::uint32_t const slot =
            ::fixy::narrow<std::uint32_t>(program.is_external.size()).expect("a program has few slots");
        (void)program.is_external.append(is_external).expect("a program has few slots");
        return slot;
    };
    for (std::size_t op = 0; op < kMostOps; ++op) {
        ProgramOp made{};
        std::uint64_t const inputs = random.below(kMostInputs);
        for (std::uint64_t input = 0; input < inputs; ++input) {
            std::uint64_t const slots = program.is_external.size();
            // One read of some starts a slot: an external one, or the result of an outer op.
            std::uint64_t const draw = random.below(16);
            bool const is_new = slots == 0 || draw < 4;
            std::uint32_t const slot =
                is_new ? add_slot(draw != 0)
                       : ::fixy::narrow<std::uint32_t>(random.below(slots)).expect("a program has few slots");
            (void)made.inputs.append(slot).expect("an op has few inputs");
        }
        std::uint64_t const outputs = 1 + random.below(kMostOutputs);
        for (std::uint64_t output = 0; output < outputs; ++output) {
            bool const gives_back = inputs != 0 && random.below(3) == 0;
            std::uint32_t const slot = gives_back
                                         ? *made.inputs.view().get(random.below(inputs)).expect("an input of the op")
                                         : add_slot(false);
            (void)made.outputs.append(slot).expect("an op has few outputs");
        }
        (void)program.ops.append(made).expect("a program has few ops");
    }
    return program;
}

// The blocks of a live program.
class Blocks final {
public:
    enum class Names : std::uint8_t {
        known,
        unnamed,
        both,
    };

    Blocks(PhiloxStream& random, Names names, std::uint32_t first) noexcept
        : random_{::fixy::erase_brand(::fixy::to(random))}, names_{names}, next_{first} {}

    // The block of a slot for a new iteration: a new one, or for an external slot most times
    // the one that it has.  Some blocks with no known generation take the address of one that
    // ended.  Each block has a name of its own, so a slot can have a known generation in one
    // iteration and none in the next.
    void start_slot(::fixy::Index<kMostSlots> slot, bool is_external) noexcept {
        if (is_external && blocks_.at(slot).address != 0 && random_->below(4) != 0) return;
        ended_.set(slot, blocks_.at(slot));
        auto const other = ::fixy::Index<kMostSlots>::check(random_->below(kMostSlots)).expect("a slot of the draw");
        bool const reuses_address = ended_.at(other).address != 0 && random_->below(4) == 0;
        blocks_.set(slot, reuses_address && names_ != Names::known ? ended_block_of(other) : make_block());
    }
    [[nodiscard]] Block block_of(::fixy::Index<kMostSlots> slot) const noexcept { return blocks_.at(slot); }

    // The block that the slot had before its last new one.  With two kinds of names, the block is
    // another one at the same address, and it has no known generation.
    [[nodiscard]] Block ended_block_of(::fixy::Index<kMostSlots> slot) const noexcept {
        Block ended = ended_.at(slot);
        if (names_ != Names::known) ended.generation = StorageGeneration::unknown(AllocatorEpoch{1});
        return ended;
    }

    // A new block.  The allocator makes some blocks early, and the program gives them after later
    // ones, as an outer op does.  So some blocks are older than one or many blocks before them.
    [[nodiscard]] Block make_block() noexcept {
        auto const place = ::fixy::Index<kEarlyBlocks>::check(random_->below(kEarlyBlocks)).expect("an early block");
        std::uint32_t const early = early_.at(place);
        bool const gives_early = early != 0 && random_->below(2) == 0;
        if (gives_early || (early == 0 && random_->below(2) == 0)) early_.set(place, gives_early ? 0 : take_number());
        std::uint32_t const number = gives_early ? early : take_number();
        bool const is_known = names_ == Names::known || (names_ == Names::both && random_->below(2) == 0);
        return is_known ? known(number) : unnamed(number % (1U << 20));
    }

private:
    // The next count of a data block, which starts again at one after its end.
    [[nodiscard]] std::uint32_t take_number() noexcept {
        std::uint32_t const number = next_;
        next_ = number + 1 == std::uint32_t{1} << 31 ? 1 : number + 1;
        return number;
    }

    ::fixy::Ref<PhiloxStream> random_;
    Names names_ = Names::known;
    std::uint32_t next_ = 1;
    // The counts of the blocks that the program did not give yet, or zero.
    static constexpr std::size_t kEarlyBlocks = 16;
    ::fixy::FixedArray<std::uint32_t, kEarlyBlocks> early_{};
    ::fixy::FixedArray<Block, kMostSlots> blocks_{};
    ::fixy::FixedArray<Block, kMostSlots> ended_{};
};

struct ModelRun {
    std::uint32_t agreed = 0;
    std::uint32_t refused = 0;
};

// Runs iterations of a live program beside the model.  One tensor of some iterations takes the
// block of another slot, a new one, or the one that its slot had before.  After a refusal the
// replay starts again, at times in the middle of an iteration.
[[nodiscard]] ModelRun run_model(PhiloxStream& random, Program const& program, Blocks& blocks,
                                 std::uint32_t iterations) noexcept {
    ModelRun run{};
    Model model{program};
    Replay replay{program};
    std::uint32_t first_op = 0;
    for (std::uint32_t iteration = 0; iteration < iterations; ++iteration) {
        model.start_iteration();
        for (::fixy::Index<kMostSlots> const slot : ::fixy::IndexRange<kMostSlots>{}) {
            for (auto const& is_external : program.is_external.view().get(slot.raw()))
                blocks.start_slot(slot, *is_external);
        }
        bool const breaks = random.below(2) == 0;
        std::uint64_t const broken_op = random.below(kMostOps);
        std::uint64_t const broken_record = random.below(kMostRecords);
        bool is_agreed = true;
        for (std::uint32_t op = first_op; is_agreed && op < kMostOps; ++op) {
            ProgramOp const& recorded = *program.ops.view().get(op).expect("an op of the program");
            ::fixy::FixedList<Block, kMostRecords> live{};
            auto const give = [&](std::uint32_t number) noexcept {
                auto const slot = ::fixy::Index<kMostSlots>::check(number).expect("a program has few slots");
                std::size_t const record = live.size();
                Block block = blocks.block_of(slot);
                if (breaks && op == broken_op && record == broken_record && model.compares(op, record)) {
                    auto const other = ::fixy::Index<kMostSlots>::check(random.below(program.is_external.size()))
                                           .expect("a slot of the program");
                    std::uint64_t const draw = random.below(4);
                    Block const ended = blocks.ended_block_of(slot);
                    block = draw == 0                       ? blocks.make_block()
                          : draw == 1 && ended.address != 0 ? ended
                                                            : blocks.block_of(other);
                }
                (void)live.append(block).expect("an op has few tensors");
            };
            for (std::uint32_t const number : recorded.inputs.view())
                give(number);
            for (std::uint32_t const number : recorded.outputs.view())
                give(number);
            std::uint32_t const inputs =
                ::fixy::narrow<std::uint32_t>(recorded.inputs.size()).expect("an op has few inputs");
            is_agreed = model.agrees(op, inputs, live.view());
            CRUCIBLE_TEST_ASSERT(kTest, replay.run_op(op, inputs, live.view()) == is_agreed);
        }
        first_op = 0;
        if (is_agreed) {
            ++run.agreed;
            continue;
        }
        ++run.refused;
        first_op = random.below(2) == 0
                     ? 0
                     : ::fixy::narrow<std::uint32_t>(random.below(kMostOps)).expect("a program has few ops");
        replay.start(program, first_op);
    }
    return run;
}

void test_model() {
    PhiloxStream random{2027};
    constexpr std::uint32_t kNearTheEnd = (std::uint32_t{1} << 31) - 1500;
    for (Blocks::Names const names :
         ::fixy::FixedArray<Blocks::Names, 3>{Blocks::Names::known, Blocks::Names::unnamed, Blocks::Names::both}) {
        ModelRun total{};
        for (std::uint32_t round = 0; round < 60; ++round) {
            Program const program = make_program(random);
            // The count of the blocks ends inside the run of one of two programs.
            Blocks blocks{random, names, round % 2 == 0 ? 1 : kNearTheEnd};
            ModelRun const run = run_model(random, program, blocks, 100);
            total.agreed += run.agreed;
            total.refused += run.refused;
        }
        CRUCIBLE_TEST_ASSERT(kTest, total.agreed > 2000 && total.refused > 500);
    }
    pass(kTest, "  random programs agree with the model of each pair of tensors\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_result_storages:\n");
    test_held();
    test_result();
    test_outside();
    test_nested();
    test_end_of_the_count();
    test_unnamed();
    test_change_of_names();
    test_middle();
    test_records();
    test_stop();
    test_model();
    ::fixy::check::pass(kTest, "test_result_storages: all tests passed\n");
    return 0;
}
