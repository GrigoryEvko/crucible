// Negative compile test.  This file must fail to compile.
//
// A transaction log belongs to one thread.  Each member takes that
// thread's owner proof, so a thread that holds no proof cannot roll the
// log back, and the rollback race between the foreground and the publish
// stage does not compile.  This call names no proof.
//
// Expected diagnostic: no rollback overload that takes no argument.

#include <crucible/Transaction.h>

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
    crucible::TransactionLog<16, Owner, RegionKey> log{};
    (void)log.rollback();
    return 0;
}
