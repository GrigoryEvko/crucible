// The hypervisor door (foundation/os/Hypervisor.h).
//
// The bits of KvmFeature and KvmHint are the bits of the Linux UAPI header
// asm/kvm_para.h.  The checks below compare each named bit with that header,
// so a bit that the header moves breaks the build.  The file reads CPUID
// through foundation/os/Cpuid.h and makes no system call.

#include <foundation/os/Hypervisor.h>

#include <foundation/os/Cpuid.h>

#include <asm/kvm_para.h>

#include <cstdint>

namespace foundation::os {

#if defined(__x86_64__)

namespace {

// The bit of a feature or of a hint at position.
template <class E>
[[nodiscard]] consteval E bit_at(unsigned position) {
    return static_cast<E>(std::uint32_t{1} << position);
}

static_assert(kHypervisorBaseLeaf == KVM_CPUID_SIGNATURE, "the base leaf of KVM moved");
static_assert(kHypervisorBaseLeaf + kHypervisorFeatureOffset == KVM_CPUID_FEATURES,
              "the leaf of the KVM features moved");
static_assert(KvmFeature::clocksource == bit_at<KvmFeature>(KVM_FEATURE_CLOCKSOURCE));
static_assert(KvmFeature::nop_io_delay == bit_at<KvmFeature>(KVM_FEATURE_NOP_IO_DELAY));
static_assert(KvmFeature::mmu_op == bit_at<KvmFeature>(KVM_FEATURE_MMU_OP));
static_assert(KvmFeature::clocksource2 == bit_at<KvmFeature>(KVM_FEATURE_CLOCKSOURCE2));
static_assert(KvmFeature::async_pf == bit_at<KvmFeature>(KVM_FEATURE_ASYNC_PF));
static_assert(KvmFeature::steal_time == bit_at<KvmFeature>(KVM_FEATURE_STEAL_TIME));
static_assert(KvmFeature::pv_eoi == bit_at<KvmFeature>(KVM_FEATURE_PV_EOI));
static_assert(KvmFeature::pv_unhalt == bit_at<KvmFeature>(KVM_FEATURE_PV_UNHALT));
static_assert(KvmFeature::pv_tlb_flush == bit_at<KvmFeature>(KVM_FEATURE_PV_TLB_FLUSH));
static_assert(KvmFeature::async_pf_vmexit == bit_at<KvmFeature>(KVM_FEATURE_ASYNC_PF_VMEXIT));
static_assert(KvmFeature::pv_send_ipi == bit_at<KvmFeature>(KVM_FEATURE_PV_SEND_IPI));
static_assert(KvmFeature::poll_control == bit_at<KvmFeature>(KVM_FEATURE_POLL_CONTROL));
static_assert(KvmFeature::pv_sched_yield == bit_at<KvmFeature>(KVM_FEATURE_PV_SCHED_YIELD));
static_assert(KvmFeature::async_pf_int == bit_at<KvmFeature>(KVM_FEATURE_ASYNC_PF_INT));
static_assert(KvmFeature::msi_ext_dest_id == bit_at<KvmFeature>(KVM_FEATURE_MSI_EXT_DEST_ID));
static_assert(KvmFeature::hc_map_gpa_range == bit_at<KvmFeature>(KVM_FEATURE_HC_MAP_GPA_RANGE));
static_assert(KvmFeature::migration_control == bit_at<KvmFeature>(KVM_FEATURE_MIGRATION_CONTROL));
static_assert(KvmFeature::clocksource_stable == bit_at<KvmFeature>(KVM_FEATURE_CLOCKSOURCE_STABLE_BIT));
static_assert(KvmHint::realtime == bit_at<KvmHint>(KVM_HINTS_REALTIME));

}  // namespace

core::Option<HypervisorFacts> read_hypervisor_facts() noexcept {
    return decode_hypervisor_facts([](std::uint32_t leaf) noexcept { return read_cpuid(leaf, 0); });
}

#endif

}  // namespace foundation::os
