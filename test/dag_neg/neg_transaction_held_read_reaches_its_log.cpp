// Negative compile test.  This file must fail to compile.
//
// A read of the transaction of a draft of a held TransactionLog, whose body
// captures the log by a reference to const and reads it.  A body that reaches
// its log could reach a door that claims the slot that the body reads.  The
// read door of a held log refuses a body that reaches the log, also through a
// reference to const, as each door of a holder does.

#include <crucible/MerkleDag.h>
#include <crucible/Transaction.h>
#include <fixy/Core.h>

#include <utility>

// A valid owner, so the read is refused for its body alone.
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
    auto log = ::fixy::mint_keyed(crucible::transaction_log_owner<4, Owner, RegionKey>);
    auto draft = log.begin_tx(owner, ::fixy::session::StepId{1});
    auto const read = log.with_draft(
        owner, draft, [&read_only = std::as_const(log), &owner](crucible::Transaction const& tx) noexcept {
            return tx.step_id.get() + (read_only.active(owner).is_some() ? 1u : 0u);
        });
    log.abandon(owner, std::move(draft));
    return read.is_ok() ? 0 : 1;
}
