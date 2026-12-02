// Sentinel TU: compiles the header under the project warning and contract flags
// so its static_asserts run.

#include <crucible/mimic/Fence.h>

#include <fixy/Core.h>

namespace mf = crucible::mimic;
using BS = foundation::algebra::lattices::BarrierStrength;
using MS = foundation::algebra::lattices::MemoryScope;
using FA = mf::FenceArch;

// These assertions duplicate the golden lowering table on purpose.  A change to
// the table has to be made in both places.
static_assert(mf::lower_fence<BS::None, MS::Thread, FA::X86>().kind == mf::FenceKind::NoOp);
static_assert(mf::lower_fence<BS::CompilerBarrier, MS::Thread, FA::Gpu>().kind == mf::FenceKind::CompilerBarrier);

// x86 is TSO, so acquire and release are free.  Only seqcst and full need
// mfence.
static_assert(mf::lower_fence<BS::AcquireLoad, MS::System, FA::X86>().kind == mf::FenceKind::CompilerBarrier);
static_assert(mf::lower_fence<BS::SeqCst, MS::System, FA::X86>().kind == mf::FenceKind::X86Mfence);

static_assert(mf::lower_fence<BS::AcqRel, MS::Inner, FA::Arm>()
              == mf::FenceSpec{mf::FenceKind::ArmDmb, mf::FenceDomain::ArmIsh, mf::FenceOrder::AcqRel});
static_assert(mf::lower_fence<BS::ReleaseStore, MS::Outer, FA::Arm>().domain == mf::FenceDomain::ArmOsh);
static_assert(mf::lower_fence<BS::FullFence, MS::System, FA::Arm>().domain == mf::FenceDomain::ArmSy);

static_assert(mf::lower_fence<BS::AcqRel, MS::Cta, FA::Gpu>().domain == mf::FenceDomain::GpuCta);
static_assert(mf::lower_fence<BS::SeqCst, MS::Gpu, FA::Gpu>().order == mf::FenceOrder::SeqCst);
static_assert(mf::lower_fence<BS::AcqRel, MS::Warp, FA::Gpu>().kind == mf::FenceKind::CompilerBarrier);

// The mnemonic of the x86 full fence and of the PTX fence of the device.
static_assert(mf::fence_mnemonic(mf::lower_fence<BS::SeqCst, MS::System, FA::X86>()) == ::fixy::TextView{"mfence"});
static_assert(mf::fence_mnemonic(mf::lower_fence<BS::SeqCst, MS::Gpu, FA::Gpu>()) == ::fixy::TextView{"fence.sc.gpu"});

static_assert(mf::fence_arch_scope_consistent(FA::Gpu, MS::Cta));
static_assert(!mf::fence_arch_scope_consistent(FA::X86, MS::Cta));
static_assert(!mf::fence_strength_meets_scope(BS::ReleaseStore, MS::Gpu));

namespace {

// The static_asserts above exercise only the consteval path.  This runs the
// same table with arguments that the constant folder cannot see, so a fault
// of the run-time path fails the test.
[[nodiscard]] int check_runtime_lowering() noexcept {
    volatile auto strength_source = BS::AcqRel;
    volatile auto scope_source = MS::Cta;
    volatile auto arch_source = FA::Gpu;
    mf::FenceSpec const spec = mf::fence_spec_for(static_cast<BS>(strength_source), static_cast<MS>(scope_source),
                                                  static_cast<FA>(arch_source));
    if (spec.kind != mf::FenceKind::GpuFence || spec.domain != mf::FenceDomain::GpuCta) return 2;
    // The order of an AcqRel barrier is not SeqCst, so the mnemonic is the
    // acquire-release fence of the CTA.
    if (!(mf::fence_mnemonic(spec) == ::fixy::TextView{"fence.acq_rel.cta"})) return 3;
    return 0;
}

}  // namespace

int main() {
    if (int const failed = check_runtime_lowering(); failed != 0) {
        ::fixy::report(::fixy::Sink::Err, "fence: the run-time lowering of a CTA acq_rel fence is wrong ({})\n",
                       failed);
        return failed;
    }

    // The volatile read forces the lookup out of a constant-evaluation context.
    volatile int sel = 0;
    auto strength = sel == 0 ? BS::SeqCst : BS::None;
    auto spec = mf::fence_spec_for(strength, MS::System, FA::X86);
    if (spec.kind != mf::FenceKind::X86Mfence) {
        ::fixy::report(::fixy::Sink::Err, "fence: x86 system seqcst must lower to mfence\n");
        return 1;
    }
    ::fixy::report(::fixy::Sink::Out, "fence lowering OK ({})\n", mf::fence_mnemonic(spec));
    return 0;
}
