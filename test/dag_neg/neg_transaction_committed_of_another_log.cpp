// Negative compile test.  This file must fail to compile.
//
// A CommittedTx of a held TransactionLog holds the brand of its log.  Two
// mints give two logs of two brands, so a CommittedTx of one log reaches no
// door of the other: the slot and the claim of one log would name a
// different transaction in the second.

#include <crucible/Transaction.h>
#include <fixy/Core.h>

#include <utility>

// A valid owner, so the activation is refused for its CommittedTx alone.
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
    auto first = ::fixy::mint_keyed(crucible::transaction_log_owner<4, Owner, RegionKey>);
    auto second = ::fixy::mint_keyed(crucible::transaction_log_owner<4, Owner, RegionKey>);
    auto draft = first.begin_tx(owner, ::fixy::session::StepId{1});
    first.abandon(owner, std::move(draft));
    auto committed = first.active(owner);
    static_cast<void>(second.activate(owner, std::move(committed).expect("the first log has none")));
    return 0;
}
