#include <crucible/cog/SrIov.h>

// A plan under the public source tag is not a declared plan.  The tag of a
// declared plan is keyed, so only mint_sriov_plan gives one, and a copy of the
// old mint_tagged call does not compile.  The plan of the copy names a zero
// cog and no interface, which the mint refuses.

int main() {
    namespace sriov = crucible::cog::sriov;

    sriov::DeclaredSrIovPlan const plan = ::fixy::mint_tagged<::fixy::tags::source::SrIov>(sriov::SrIovPlan{});
    (void)plan;
    return 0;
}
