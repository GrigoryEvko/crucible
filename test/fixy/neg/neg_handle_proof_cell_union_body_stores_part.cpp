// A union is a body of a door of a ProofCell, and it can keep a Ref of a part of the
// value.  The caller names the union, so the Ref would outlive the door, and a later read
// through it would reach the value with no proof.  A union can have a call operator, so
// the door reads its members as those of a class.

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

union KeepsACount {
    int number;
    ::fixy::Option<::fixy::Ref<Count, CountBrand>> slot;

    constexpr KeepsACount() noexcept : slot{::fixy::none} {}
    void operator()(Tally& /*tally*/) noexcept { slot = ::fixy::none; }
};

class OwnerStage {
public:
    static void leak(::fixy::handle::ProofCell<Tally, OwnerProof>& cell, KeepsACount& keeps) noexcept {
        OwnerProof const proof{};
        cell.with(proof, keeps);
    }
};

int main() {
    ::fixy::handle::ProofCell<Tally, OwnerProof> cell{Tally{}};
    KeepsACount keeps{};
    OwnerStage::leak(cell, keeps);
    return 0;
}
