// A body of a door of a ProofCell gives a result that holds no borrow.  A
// reference to the value would leave the door, and a second thread that gets
// the reference would read the value with no proof.

#include <fixy/handle/ProofCell.h>
#include <foundation/Transfer.h>

class OwnerStage;

class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] OwnerProof final {
    OwnerProof() noexcept {}
    friend class OwnerStage;

public:
    OwnerProof(OwnerProof const&) = delete("a proof names the one owner thread of the cell");
    ~OwnerProof() {}
};

class OwnerStage {
public:
    static int& leak(::fixy::handle::ProofCell<int, OwnerProof>& cell) noexcept {
        OwnerProof const proof{};
        return cell.with(proof, [](int& value) noexcept -> int& { return value; });
    }
};

int main() {
    ::fixy::handle::ProofCell<int, OwnerProof> cell{1};
    return OwnerStage::leak(cell);
}
