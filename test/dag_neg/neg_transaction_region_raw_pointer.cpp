// Negative compile test.  This file must fail to compile.
//
// TransactionLog::commit takes the key of the region in the store that owns
// it.  A raw RegionNode* is a borrow with no expiry: a read through it after
// the store released the region reads freed memory.  So it does not convert
// to a key, and the log refuses it.
//
// Companion: neg_transaction_region_key_of_other_store.cpp refuses a key of
// a different store.

#include <crucible/MerkleDag.h>
#include <crucible/Transaction.h>
#include <fixy/Ctx.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

// A valid owner, so the commit is refused for its region argument alone.
class Owner {
public:
    static Owner claim() noexcept { return Owner{}; }
    Owner(const Owner&) = delete;
    ~Owner() {}

private:
    Owner() noexcept {}
};

// A valid key of a region: the fixture has no store, so an id stands in for it.
struct FixtureRegions final {};
using RegionKey = ::fixy::Id<FixtureRegions, std::uint64_t>;

int main() {
    const Owner owner = Owner::claim();
    crucible::TransactionLog<16, Owner, RegionKey> log{};
    // The log stamps with its own count, so no call takes a tag.
    auto draft = log.begin_tx(owner, ::fixy::session::StepId{1});
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[main]: the fixture gives a raw pointer to a typed door, and the door refuses it")
    crucible::RegionNode* region = nullptr;
    (void)log.commit(owner, std::move(draft), region, crucible::ContentHash{}, crucible::MerkleHash{1});
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    return 0;
}
