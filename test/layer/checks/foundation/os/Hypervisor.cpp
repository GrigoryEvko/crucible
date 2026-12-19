// The compile-time checks of foundation/os/Hypervisor.h.

#include <foundation/os/Hypervisor.h>

#include <foundation/core/Index.h>

#include <cstdint>

namespace foundation::os {

#if defined(__x86_64__)

// The named bits of KVM: bits 0 to 7, 9 to 17 and 24 of the features, and
// bit 0 of the hints.  Reflection over the enumerators gives each mask.
static_assert(detail::named_mask_of<KvmFeature> == 0x0103FEFFU);
static_assert(detail::named_mask_of<KvmHint> == 0x00000001U);

// A word splits into its named bits and the count of the others: bit 5 is
// steal_time, and bits 8 and 30 have no name.
static_assert(known_bits_of<KvmFeature>(0x40000120U).named.raw() == 0x00000020U);
static_assert(known_bits_of<KvmFeature>(0x40000120U).unnamed_count.raw() == 2);

// The words of a signature, the low byte first, give its kind and its bytes.
static_assert(detail::kind_of_signature(HypervisorSignature{
                  CpuidWords{.eax = 0, .ebx = 0x4B4D564BU, .ecx = 0x564B4D56U, .edx = 0x0000004DU}})
              == HypervisorKind::kvm);
using SignaturePosition = core::Index<HypervisorSignature::capacity>;
static_assert(detail::kKvmSignature.byte_at(SignaturePosition::check(0).expect("a position")) == 'K');
static_assert(detail::kKvmSignature.byte_at(SignaturePosition::check(8).expect("a position")) == 'M');
static_assert(detail::kKvmSignature.byte_at(SignaturePosition::check(9).expect("a position")) == '\0');

// Bit 31 of ECX of leaf 1 is the presence of a hypervisor.
static_assert(presence_of_feature_leaf(CpuidWords{.ecx = std::uint32_t{1} << 31U}) == HypervisorPresence::present);
static_assert(presence_of_feature_leaf(CpuidWords{.ecx = 0x7FFFFFFFU}) == HypervisorPresence::absent);

// A largest leaf at or past the end of the range of a hypervisor gives no
// leaf of the rates.
static_assert(detail::timing_leaf_of(kHypervisorBaseLeaf, 0x40000010U).is_some());
static_assert(detail::timing_leaf_of(kHypervisorBaseLeaf, 0x4000000FU).is_none());
static_assert(detail::timing_leaf_of(kHypervisorBaseLeaf, kHypervisorLeafEnd).is_none());

#endif

}  // namespace foundation::os
