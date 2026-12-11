// A body of a door of a ProofCell stores no borrow of the value, or of a
// part of it, into an object that it captures.  The borrow would outlive the
// door, and a later read through it would reach the value with no proof.  A
// store of data of the caller into the value stays permitted.

#include <fixy/Core.h>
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

// The count states its brand, so a Ref of it names that brand.
struct CountBrand {};
struct Count {
    using brand_type = CountBrand;
    int value = 0;
};

struct Tally {
    Count count{};
};

// An object outside the cell that keeps a borrow of a count.
struct Outside {
    ::fixy::Option<::fixy::Ref<Count, CountBrand>> slot{};
};

class OwnerStage {
public:
    static void leak(::fixy::handle::ProofCell<Tally, OwnerProof>& cell, Outside& outside) noexcept {
        OwnerProof const proof{};
        cell.with(proof, [&outside](Tally& tally) noexcept { outside.slot = ::fixy::some(::fixy::to(tally.count)); });
    }
};

int main() {
    ::fixy::handle::ProofCell<Tally, OwnerProof> cell{Tally{}};
    Outside outside{};
    OwnerStage::leak(cell, outside);
    return 0;
}
