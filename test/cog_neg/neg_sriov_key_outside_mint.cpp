#include <crucible/cog/SrIov.h>

// The key of the tag of a declared plan has a private constructor, and its one
// friend is the door of mint_sriov_plan.  A file that writes the key at the
// keyed retag does not compile, so no file tags a plan that the mint did not
// check.

int main() {
    namespace sriov = crucible::cog::sriov;

    sriov::DeclaredSrIovPlan const plan = ::fixy::retag<sriov::declared::SrIov>(
        ::fixy::mint_tagged<::fixy::tags::source::SrIov>(sriov::SrIovPlan{}), sriov::detail::SrIovKey{});
    (void)plan;
    return 0;
}
