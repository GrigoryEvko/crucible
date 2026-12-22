// The compile-time checks of foundation/core/MemoryForms.h.

#include <foundation/core/MemoryForms.h>

namespace foundation::os::detail {

// The lean build checks nothing and takes the masked arms.
static_assert(memory_profile_of(MemoryBuild{})
              == MemoryProfile{.checks_overlap = false, .checks_shadow = false, .uses_masked_arms = true});

// Each build with the test oracles ends a memcpy of two ranges that
// overlap and a run past the end of its object.  A build of the full UBSan has
// the oracles and neither of the other sanitizers, and it keeps the masked
// arms.
static_assert(memory_profile_of(MemoryBuild{.has_test_oracles = true})
              == MemoryProfile{
                  .checks_overlap = true, .checks_shadow = false, .checks_object = true, .uses_masked_arms = true});

// AddressSanitizer and ThreadSanitizer see no masked access, so neither
// build takes a masked arm, and only AddressSanitizer has a shadow.
static_assert(memory_profile_of(MemoryBuild{.has_address_sanitizer = true, .has_test_oracles = true})
              == MemoryProfile{
                  .checks_overlap = true, .checks_shadow = true, .checks_object = true, .uses_masked_arms = false});
static_assert(memory_profile_of(MemoryBuild{.has_thread_sanitizer = true, .has_test_oracles = true})
              == MemoryProfile{
                  .checks_overlap = true, .checks_shadow = false, .checks_object = true, .uses_masked_arms = false});
static_assert(!memory_profile_of(MemoryBuild{.has_address_sanitizer = true}).uses_masked_arms);
static_assert(!memory_profile_of(MemoryBuild{.has_thread_sanitizer = true}).uses_masked_arms);

// The profile of this build follows its sanitizers and its oracles.
static_assert(kMemoryProfile == memory_profile_of(kMemoryBuild));
static_assert(kMemoryProfile.checks_overlap == ::foundation::has_test_oracles);
#if defined(__SANITIZE_ADDRESS__)
static_assert(kMemoryProfile.checks_shadow && !kMemoryProfile.uses_masked_arms);
#elif defined(__SANITIZE_THREAD__)
static_assert(!kMemoryProfile.checks_shadow && !kMemoryProfile.uses_masked_arms);
#else
static_assert(!kMemoryProfile.checks_shadow && kMemoryProfile.uses_masked_arms);
#endif

}  // namespace foundation::os::detail
