// The body of a door of a ProofCell calls the door of the same cell again.  The
// thread holds the proof for the whole call, so the proof does not stop it.  The inner
// body clears the list while the outer body reads an element, and the outer body would
// then read a freed object.  The door refuses a body that reaches a writer of a cell of
// this class.

#include <fixy/Core.h>
#include <fixy/handle/ProofCell.h>
#include <foundation/Transfer.h>
#include <foundation/effects/Effect.h>

class OwnerStage;

class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] OwnerProof final {
    OwnerProof() noexcept {}
    friend class OwnerStage;

public:
    OwnerProof(OwnerProof const&) = delete("a proof names the one owner thread of the cell");
    ~OwnerProof() {}
};

using Boxes = ::fixy::FixedList<::fixy::Box<int>, 4>;

class OwnerStage {
public:
    static int read_after_a_clear(::fixy::handle::ProofCell<Boxes, OwnerProof>& cell) noexcept {
        OwnerProof const proof{};
        return cell.with(proof, [&cell, &proof](Boxes& boxes) noexcept {
            int total = 0;
            for (::fixy::Box<int> const& box : boxes.view()) {
                cell.with(proof, [](Boxes& same) noexcept { same.clear(); });
                total += *box;
            }
            return total;
        });
    }
};

int main() {
    Boxes boxes{};
    static_cast<void>(boxes.append(::fixy::mint_box<int>(::foundation::effects::testing::test().alloc, 7)));
    ::fixy::handle::ProofCell<Boxes, OwnerProof> cell{static_cast<Boxes&&>(boxes)};
    return OwnerStage::read_after_a_clear(cell);
}
