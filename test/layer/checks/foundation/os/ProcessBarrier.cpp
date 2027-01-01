// The compile-time checks of foundation/os/ProcessBarrier.h.

#include <foundation/os/ProcessBarrier.h>

#include <foundation/core/Choice.h>
#include <foundation/core/RecallGate.h>
#include <foundation/os/Errno.h>

#include <type_traits>

namespace foundation::os::detail::process_barrier_self_test {

// Only the registration gives the proof: no public constructor builds one, and no copy of
// bytes does.  A copy of a proof is permitted, because it holds no resource.
static_assert(!std::is_default_constructible_v<ProcessBarrier>);
static_assert(!std::is_trivially_copyable_v<ProcessBarrier>);
static_assert(std::is_nothrow_copy_constructible_v<ProcessBarrier>);
static_assert(std::is_empty_v<ProcessBarrier>);

// A kernel can refuse the registration, and a later filter can refuse the barrier of a registered process.
static_assert(std::is_same_v<decltype(register_process_barrier()), ::foundation::core::Result<ProcessBarrier, Errno>>);
static_assert(
    std::is_same_v<decltype(&ProcessBarrier::try_run),
                   ::foundation::core::Result<::foundation::core::Unit, Errno> (ProcessBarrier::*)() const noexcept>);
static_assert(noexcept(register_process_barrier()));

// The barrier settles a gate of each light side, because it reaches each thread of the process.
static_assert(::foundation::core::RecallBarrier<ProcessBarrier, ::foundation::core::RecallGate<>>);
static_assert(::foundation::core::RecallBarrier<ProcessBarrier,
                                                ::foundation::core::RecallGate<::foundation::core::ProcessorLight>>);

}  // namespace foundation::os::detail::process_barrier_self_test
