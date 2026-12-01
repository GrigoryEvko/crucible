#include <crucible/cntp/_wip/GpuDirect.h>

// A plan under the public source tag is not a declared plan.  The tag of a
// declared plan is keyed, so only a mint of a plan gives one, and a copy of
// the old mint_tagged call does not compile.  The plan of the copy names no
// GPU and no NIC, which validate_mr_plan refuses.

int main() {
    namespace gd = crucible::cntp::_wip::gpu_direct;

    gd::DeclaredGpuDirectMrPlan const plan = ::fixy::mint_tagged<gd::wip_source::GpuDirect>(gd::GpuDirectMrPlan{
        .gpu_base = gd::admit_gpu_virtual_address(0x1000u).expect("the address is not null"),
        .bytes = gd::admit_gpu_direct_bytes(4096).expect("the byte count is positive"),
    });
    (void)plan;
    return 0;
}
