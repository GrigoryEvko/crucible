// The claim of the one live holder of a tag (foundation/permissions/
// SingletonClaim.h).  A second mint of a tag while a claim lives gives no
// value, and the end of the claim frees the tag.  A claim that moved into
// its owner keeps the tag until the owner ends, and the claim that it moved
// out of frees nothing.  The claims of two tags do not meet, and the claim of
// a tag does not meet the singleton root of the same tag.

#include <foundation/core/Choice.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/SingletonClaim.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

#include <utility>

// A tag of a claim has a stable identity, so it has external linkage.
namespace test_singleton_claim_tags {
struct Broker {
    using permission_row = ::foundation::effects::Row<>;
};
struct Other {};
}  // namespace test_singleton_claim_tags

namespace {

namespace fp = ::foundation::permissions;

using test_singleton_claim_tags::Broker;
using test_singleton_claim_tags::Other;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// An owner that holds its claim for its whole life.
class BrokerOwner final {
public:
    explicit BrokerOwner(fp::SingletonClaim<Broker>&& claim) noexcept : claim_{std::move(claim)} {}

private:
    fp::SingletonClaim<Broker> claim_;
};

// A second mint while a claim lives gives no value, and the end of the claim
// frees the tag.
void a_claim_holds_its_tag_until_its_end() {
    {
        auto first = fp::mint_singleton_claim<Broker>();
        CRUCIBLE_TEST_ASSERT(kTest, first.is_some());
        CRUCIBLE_TEST_ASSERT(kTest, fp::mint_singleton_claim<Broker>().is_none());
    }
    CRUCIBLE_TEST_ASSERT(kTest, fp::mint_singleton_claim<Broker>().is_some());
    ::fixy::check::pass(kTest, "a claim holds its tag until its end\n");
}

// A claim that moved into its owner keeps the tag for the life of the owner.
// The Option that it moved out of ends first and frees nothing.
void a_moved_claim_keeps_the_tag_for_its_owner() {
    {
        auto minted = fp::mint_singleton_claim<Broker>();
        CRUCIBLE_TEST_ASSERT(kTest, minted.is_some());
        BrokerOwner const owner{std::move(minted).expect("the first claim of the tag")};
        CRUCIBLE_TEST_ASSERT(kTest, fp::mint_singleton_claim<Broker>().is_none());
        static_cast<void>(owner);
    }
    CRUCIBLE_TEST_ASSERT(kTest, fp::mint_singleton_claim<Broker>().is_some());
    ::fixy::check::pass(kTest, "a claim that moved into its owner keeps the tag for the life of the owner\n");
}

// The claims of two tags do not meet, and the claim of a tag does not meet
// the singleton root of the same tag.
void claims_of_two_tags_stay_apart() {
    auto broker = fp::mint_singleton_claim<Broker>();
    auto other = fp::mint_singleton_claim<Other>();
    CRUCIBLE_TEST_ASSERT(kTest, broker.is_some() && other.is_some());
    fp::with_singleton_root<Broker>([](fp::ErasedPermission<Broker>&& root) noexcept { return std::move(root); });
    CRUCIBLE_TEST_ASSERT(kTest, fp::mint_singleton_claim<Broker>().is_none());
    ::fixy::check::pass(kTest, "the claims of two tags, and a claim and a singleton root, stay apart\n");
}

}  // namespace

int main() {
    a_claim_holds_its_tag_until_its_end();
    a_moved_claim_keeps_the_tag_for_its_owner();
    claims_of_two_tags_stay_apart();
    return 0;
}
