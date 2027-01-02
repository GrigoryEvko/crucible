// Tests of a Vigil whose replay computes (ReplayUse of crucible/CrucibleContext.h).
//
// The guard of an op holds no storage, so a forward that moves its tensors in another way
// matches the guard of each op of its region.  A kernel of the plan of the region would then
// compute another result.  A Vigil that computes compares each tensor with the region, so such
// a forward diverges at its first other tensor, and the recording of it gives the next region.
// A Vigil that only follows the front end replays the same forward.
//
//   same        a forward with new blocks in each iteration replays each op, also with no mark
//               of a forward
//   other ones  a read of another result, a result in the storage of an input with a write in
//               place behind it, a batch in a result of the forward, and a new storage for an op
//               in place diverge at their op
//   tail        an op with a scalar tail keeps the compare for the ops after it
//   switch      an iteration that goes on in the region of another path compares its later ops
//
// test_vigil_dispatch_built.cpp compares the tensors of an op whose entry the dispatch builds.

#include <crucible/ScalarTail.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/ValidatedOp.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "vigil_harness.h"

#include <cstdint>

namespace {

using crucible::DispatchResult;
using crucible::ForwardExit;
using crucible::IterationDetector;
using crucible::ReplayUse;
using crucible::TensorMeta;
using crucible::TraceRing;
using crucible::Vigil;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The forward of the tests:
//
//   op 0    result 0 = scale(parameter, batch)
//   op 1    result 1 = scale(result 0, batch of the op)
//   op 2    result 2 = relu(result 0, parameter)
//   op 3    result 2 = add in place(result 2, result 1)
//   op 4    result 4 = multiply(result 0, result 1)
//   op 5    result 5 = sum(result 4, result 2)
constexpr std::uint32_t kOps = 6;

enum class Forward : std::uint8_t {
    Same,
    // Op 4 reads result 1 two times.
    OtherResult,
    // Op 2 gives back its input, so the write in place of op 3 also changes result 0.
    GivesBackInput,
    // The batch of op 1 is result 0.
    BatchOfResult,
    // Op 3 makes a new storage.
    NewStorage,
};
// The op where each forward leaves the region of Forward::Same.
[[nodiscard]] constexpr std::uint32_t first_other_op(Forward forward) noexcept {
    switch (forward) {
        case Forward::Same:
            return kOps;
        case Forward::OtherResult:
            return 4;
        case Forward::GivesBackInput:
            return 2;
        case Forward::BatchOfResult:
            return 1;
        case Forward::NewStorage:
            return 3;
        default:
            ::fixy::unreachable();
    }
}
constexpr ::fixy::FixedArray<Forward, 4> kOtherForwards{Forward::OtherResult, Forward::GivesBackInput,
                                                        Forward::BatchOfResult, Forward::NewStorage};

// Whether the allocator of the front end gives each block a generation.
enum class Names : std::uint8_t {
    Known,
    Unnamed,
};
enum class Marks : std::uint8_t {
    Forward,
    None,
};
enum class Tail : std::uint8_t {
    None,
    OnFirstOp,
};

// A forward on the branch calls another operator at kBranchOp.
enum class Path : std::uint8_t {
    Straight,
    Branch,
};
constexpr std::uint32_t kBranchOp = 3;

using Tensors = ::fixy::FixedArray<TensorMeta, 3>;

// A program of one model in a Vigil with the use.
class Program {
public:
    explicit Program(ReplayUse use, Names names = Names::Known, Tail tail = Tail::None)
        : vigil{crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()},
                                     Vigil::Config{.replay_use = use})},
          names_{names},
          tail_{tail} {}

    // Runs one forward, and gives how many of its ops replayed.
    std::uint32_t run(Forward forward, Marks marks = Marks::Forward, Path path = Path::Straight) {
        constexpr IterationDetector::ModelNumber kModel{0};
        if (marks == Marks::Forward) vigil.mark_forward_entry(vigil.mint_producer_context(), kModel);
        std::uint32_t compiled = 0;
        for (std::uint32_t op = 0; op < kOps; ++op)
            compiled += give_(op, path, tensors_of_(forward, op)).is_compiled() ? 1U : 0U;
        ++iteration_;
        if (marks == Marks::Forward)
            vigil.mark_forward_exit(vigil.mint_producer_context(), kModel, ForwardExit::returned);
        CRUCIBLE_TEST_ASSERT(kTest, vigil.flush(kTest).is_ok());
        return compiled;
    }

    // Runs the forward until its region replays each op, and then some times more.
    void settle(Forward forward, Marks marks = Marks::Forward, Path path = Path::Straight) {
        std::uint32_t compiled = 0;
        for (std::uint32_t call = 0; call < 8; ++call)
            compiled = run(forward, marks, path);
        CRUCIBLE_TEST_ASSERT(kTest, compiled == kOps);
    }

    Vigil vigil;

private:
    [[nodiscard]] TensorMeta tensor_(std::uint32_t block) const noexcept {
        TensorMeta tensor{};
        tensor.set_shape(crucible::vector_tensor_shape(crucible::tensor_dim(1024)));
        tensor.dtype = crucible::ScalarType::Float;
        tensor.device_type = crucible::DeviceType::CPU;
        tensor.device_idx = 0;
        tensor.layout = crucible::Layout::Strided;
        tensor.data_ptr =
            crucible::mint_synthetic_data_ptr(crucible::SyntheticAddress{0x100000 + std::uint64_t{block} * 0x1000});
        if (names_ == Names::Known)
            tensor.storage_generation = crucible::StorageGeneration::known(crucible::AllocationCount{block});
        return tensor;
    }

    // The two inputs and the output of an op.  Each iteration has new blocks, in the order in
    // which the program makes them.
    [[nodiscard]] Tensors tensors_of_(Forward forward, std::uint32_t op) const noexcept {
        std::uint32_t const first = 16 * (iteration_ + 1);
        TensorMeta const parameter = tensor_(1);
        TensorMeta const batch = tensor_(first);
        TensorMeta const batch_of_op = tensor_(first + 1);
        auto const made = [this, first](std::uint32_t number) noexcept { return tensor_(first + 2 + number); };
        TensorMeta const relu = forward == Forward::GivesBackInput ? made(0) : made(2);
        switch (op) {
            case 0:
                return Tensors{parameter, batch, made(0)};
            case 1:
                return Tensors{made(0), forward == Forward::BatchOfResult ? made(0) : batch_of_op, made(1)};
            case 2:
                return Tensors{made(0), parameter, relu};
            case 3:
                return Tensors{relu, made(1), forward == Forward::NewStorage ? made(3) : relu};
            case 4:
                return Tensors{forward == Forward::OtherResult ? made(1) : made(0), made(1), made(4)};
            case 5:
                return Tensors{made(4), forward == Forward::NewStorage ? made(3) : relu, made(5)};
            default:
                ::fixy::unreachable();
        }
    }

    [[nodiscard]] DispatchResult give_(std::uint32_t op, Path path, Tensors const& tensors) {
        (void)vigil.take_entry_marks(vigil.mint_producer_context());
        bool const is_branch_op = path == Path::Branch && op == kBranchOp;
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{(is_branch_op ? 0x50000 : 0x40000) + op};
        entry.shape_hash = crucible::ShapeHash{0x400};
        entry.num_inputs = 2;
        entry.num_outputs = 1;
        if (tail_ == Tail::OnFirstOp && op == 0) give_tail_();
        return crucible::test::dispatch_synthetic(vigil, entry, tensors, 3);
    }

    // Gives the next op a tail of one data scalar.
    void give_tail_() {
        crucible::ScalarTail tail{};
        CRUCIBLE_TEST_ASSERT(kTest, tail.try_append(iteration_, 5, crucible::ScalarType2::INT));
        vigil.op_record_stack(vigil.mint_producer_context()).give_live_tail(tail);
    }

    std::uint32_t iteration_ = 0;
    Names names_ = Names::Known;
    Tail tail_ = Tail::None;
};

// The same forward replays each op in each use, and nothing diverges.
void test_the_same_forward_replays() {
    for (Names const names : ::fixy::FixedArray<Names, 2>{Names::Known, Names::Unnamed}) {
        for (Marks const marks : ::fixy::FixedArray<Marks, 2>{Marks::Forward, Marks::None}) {
            Program program{ReplayUse::compute, names};
            CRUCIBLE_TEST_ASSERT(kTest, program.vigil.context().use() == ReplayUse::compute);
            program.settle(Forward::Same, marks);
            CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 0);
        }
    }
    ::fixy::check::pass(kTest, "  a forward with new blocks in each iteration replays\n");
}

// Another forward diverges at its first other tensor, and its own region follows.  A Vigil that
// only follows the front end replays it.
void test_another_forward_diverges_at_its_op() {
    for (Forward const other : kOtherForwards) {
        for (Names const names : ::fixy::FixedArray<Names, 2>{Names::Known, Names::Unnamed}) {
            Program program{ReplayUse::compute, names};
            program.settle(Forward::Same);
            CRUCIBLE_TEST_ASSERT(kTest, program.run(other) == first_other_op(other));
            CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 1);
            program.settle(other);
            CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 1);

            Program follower{ReplayUse::follow, names};
            follower.settle(Forward::Same);
            CRUCIBLE_TEST_ASSERT(kTest, follower.run(other) == kOps && follower.vigil.diverged_count() == 0);
        }
    }
    ::fixy::check::pass(kTest, "  a forward that moves its tensors in another way diverges at its op\n");
}

// The dispatch of an op with a tail is a function of its own, and the ops after it compare.
void test_a_tail_keeps_the_compare() {
    Program program{ReplayUse::compute, Names::Known, Tail::OnFirstOp};
    program.settle(Forward::Same);
    CRUCIBLE_TEST_ASSERT(kTest, program.run(Forward::OtherResult) == first_other_op(Forward::OtherResult));
    CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == 1);
    ::fixy::check::pass(kTest, "  an op with a scalar tail keeps the compare of the ops after it\n");
}

// An iteration that leaves the region at an op goes on in the region of the other path.  Its
// ops after that op still compare each tensor, and so do the ops of the next iteration.
void test_a_switch_of_region_keeps_the_compare() {
    for (Names const names : ::fixy::FixedArray<Names, 2>{Names::Known, Names::Unnamed}) {
        Program program{ReplayUse::compute, names};
        program.settle(Forward::Same, Marks::Forward, Path::Branch);
        program.settle(Forward::Same);
        // The iteration starts in the region of the straight path and ends in the other one.
        CRUCIBLE_TEST_ASSERT(kTest, program.run(Forward::Same, Marks::Forward, Path::Branch) == kOps);
        CRUCIBLE_TEST_ASSERT(kTest, program.run(Forward::Same, Marks::Forward, Path::Branch) == kOps);
        // So does the next one from the branch back, and there op 4 reads another result.
        static_assert(first_other_op(Forward::OtherResult) > kBranchOp);
        std::uint64_t const diverged = program.vigil.diverged_count();
        CRUCIBLE_TEST_ASSERT(kTest, program.run(Forward::OtherResult) == first_other_op(Forward::OtherResult));
        CRUCIBLE_TEST_ASSERT(kTest, program.vigil.diverged_count() == diverged + 2);

        // An iteration after a switch compares from its first op on.
        program.settle(Forward::Same, Marks::Forward, Path::Branch);
        program.settle(Forward::Same);
        CRUCIBLE_TEST_ASSERT(kTest, program.run(Forward::Same, Marks::Forward, Path::Branch) == kOps);
        CRUCIBLE_TEST_ASSERT(kTest, program.run(Forward::BatchOfResult, Marks::Forward, Path::Branch)
                                        == first_other_op(Forward::BatchOfResult));
    }
    ::fixy::check::pass(kTest, "  a switch of the region in the middle of an iteration keeps the compare\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_vigil_computes:\n");
    test_the_same_forward_replays();
    test_another_forward_diverges_at_its_op();
    test_a_tail_keeps_the_compare();
    test_a_switch_of_region_keeps_the_compare();
    ::fixy::check::pass(kTest, "test_vigil_computes: all tests passed\n");
    return 0;
}
