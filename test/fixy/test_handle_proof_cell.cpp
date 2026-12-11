// What fixy/handle/ProofCell.h claims, checked.
//
// The cell holds a value that only the holder of one thread proof reaches.
// Each door takes the proof, so code with no proof does not reach the value
// (neg_handle_proof_cell_outside_proof).  A body gets the value for the time
// of the call, and its result holds no borrow of the value
// (neg_handle_proof_cell_result_borrows).  The test runs the doors of the
// owner thread: a write through the door is the value that a later read sees.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/handle/ProofCell.h>
#include <foundation/Transfer.h>
#include <foundation/effects/Effect.h>

namespace {

class OwnerStage;

// The proof of the owner thread.  Its constructor is private, and the stage
// mints it, so no other thread holds one (the build of a token of
// foundation/Transfer.h).
class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] OwnerProof final {
    OwnerProof() noexcept {}
    friend class OwnerStage;

public:
    OwnerProof(OwnerProof const&) = delete("a proof names the one owner thread of the cell");
    OwnerProof& operator=(OwnerProof const&) = delete("a proof names the one owner thread of the cell");
    ~OwnerProof() {}
};

class OwnerStage {
public:
    [[nodiscard]] static OwnerProof mint_proof() noexcept { return OwnerProof{}; }
};

struct Tally {
    int count = 0;
    int last = 0;
};

using Cell = ::fixy::handle::ProofCell<Tally, OwnerProof>;

void test_writes_and_reads_through_the_proof(::fixy::TestRunnerCtx const& test) {
    OwnerProof const proof = OwnerStage::mint_proof();
    Cell cell{Tally{.count = 1, .last = 7}};
    cell.with(proof, [](Tally& tally) noexcept {
        ++tally.count;
        tally.last = 9;
    });
    int const count = cell.with(proof, [](Tally& tally) noexcept { return tally.count; });
    Cell const& read_only = cell;
    int const last = read_only.with(proof, [](Tally const& tally) noexcept { return tally.last; });
    CRUCIBLE_TEST_ASSERT(test, count == 2);
    CRUCIBLE_TEST_ASSERT(test, last == 9);
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_writes_and_reads_through_the_proof(test);
    return 0;
}
