// A claim of the CPUs of a run is the one owner of its CPUs, and its end gives
// them back.  A copy would give each CPU back two times, so the claim has no
// copy.

#include <fixy/concurrent/StageCpus.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Array.h>

namespace {

[[maybe_unused]] void attempt() {
    ::fixy::concurrent::StageCpuClaims claims{};
    ::foundation::core::FixedArray<::foundation::algebra::lattices::AffinityMask, 1> const clusters{
        ::foundation::algebra::lattices::AffinityMask::single(0)};
    ::fixy::concurrent::StageCpuClaim<1> const claim =
        ::fixy::concurrent::claim_stage_cpus<1>(claims, ::foundation::algebra::lattices::AffinityMask::range(0, 0),
                                                clusters, ::foundation::algebra::lattices::AffinityMask{});
    [[maybe_unused]] ::fixy::concurrent::StageCpuClaim<1> const copy = claim;
}

}  // namespace

int main() { return 0; }
