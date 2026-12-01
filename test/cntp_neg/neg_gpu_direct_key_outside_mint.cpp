#include <crucible/cntp/_wip/GpuDirect.h>

// The key of a declared plan has a private constructor, and its one friend is
// the door of the two mints of a plan.  A file that writes the key at the
// keyed retag does not compile, so each declared plan passed its check, and
// the stub doors read its identities no more.

int main() {
    namespace gd = crucible::cntp::_wip::gpu_direct;

    gd::DeclaredGpuDirectMrPlan const plan = ::fixy::retag<gd::declared::GpuDirect>(
        ::fixy::mint_tagged<gd::wip_source::GpuDirect>(gd::GpuDirectMrPlan{
            .gpu_base = gd::admit_gpu_virtual_address(0x1000u).expect("the address is not null"),
            .bytes = gd::admit_gpu_direct_bytes(4096).expect("the byte count is positive"),
        }),
        gd::detail::GpuDirectKey{});
    (void)plan;
    return 0;
}
