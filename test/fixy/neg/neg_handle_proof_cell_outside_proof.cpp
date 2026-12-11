// Each door of a ProofCell takes the proof of its owner thread.  Code on a
// second thread holds a proof of a different stage, and that proof opens no
// door of the cell, so the value stays with its one owner thread.

#include <fixy/handle/ProofCell.h>
#include <foundation/Transfer.h>

class OwnerStage;
class OtherStage;

class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] OwnerProof final {
    OwnerProof() noexcept {}
    friend class OwnerStage;

public:
    OwnerProof(OwnerProof const&) = delete("a proof names the one owner thread of the cell");
    ~OwnerProof() {}
};

class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] OtherProof final {
    OtherProof() noexcept {}
    friend class OtherStage;

public:
    OtherProof(OtherProof const&) = delete("a proof names the one owner thread of its stage");
    ~OtherProof() {}
};

class OtherStage {
public:
    static int read(::fixy::handle::ProofCell<int, OwnerProof>& cell) noexcept {
        OtherProof const proof{};
        return cell.with(proof, [](int& value) noexcept { return value; });
    }
};

int main() {
    ::fixy::handle::ProofCell<int, OwnerProof> cell{1};
    return OtherStage::read(cell);
}
