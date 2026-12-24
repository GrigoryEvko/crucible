// The compile-time checks of fixy/os/Membarrier.h.

#include <fixy/os/Membarrier.h>

#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/ProcessBarrier.h>

#include <type_traits>

namespace fixy::membarrier::detail::membarrier_self_test {

namespace eff = ::foundation::effects;

// The row of a context admits the call only with the effect Block.
using Blocking = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;
using NotBlocking = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;
static_assert(CtxAdmitsMembarrier<Blocking>);
static_assert(!CtxAdmitsMembarrier<NotBlocking>);
static_assert(!CtxAdmitsMembarrier<int>);

// A proof of the lower layer alone gives no barrier of this door.
static_assert(!std::is_constructible_v<ExpeditedBarrier, ::foundation::os::ProcessBarrier>);
static_assert(!std::is_default_constructible_v<ExpeditedBarrier>);
static_assert(std::is_nothrow_copy_constructible_v<ExpeditedBarrier>);
static_assert(!std::is_trivially_copyable_v<ExpeditedBarrier>);

}  // namespace fixy::membarrier::detail::membarrier_self_test
