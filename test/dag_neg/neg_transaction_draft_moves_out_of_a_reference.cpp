// Negative compile test.  This file must fail to compile.
//
// A helper takes a draft by a reference and moves it out, as a hand-over to a
// holder does.  The caller would keep a second draft of one claim, and the two
// would commit the one transaction two times.  A draft does not move: it stays
// where begin_tx built it, and commit or abandon takes it by reference.

#include <crucible/Transaction.h>

#include <utility>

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

using Log = crucible::TransactionLog<16, Owner, RegionKey>;

Log::Draft hand_over(Log::Draft& draft) noexcept;
Log::Draft hand_over(Log::Draft& draft) noexcept { return std::move(draft); }

int main() {
    const Owner owner = Owner::claim();
    Log log{};
    auto draft = log.begin_tx(owner, ::fixy::session::StepId{1});
    log.abandon(owner, hand_over(draft));
    return 0;
}
