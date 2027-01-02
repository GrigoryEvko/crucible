// The compile-time checks of foundation/effects/DozeRight.h.

#include <foundation/effects/DozeRight.h>

namespace foundation::effects::detail::doze_right_checks {

// The right needs the two atoms, and no other atom takes it away.
static_assert(CtxMayDoze<Ctx<Bg, Row<Effect::Bg, Effect::Alloc, Effect::Div>>>);
static_assert(CtxMayDoze<Ctx<Bg, Row<Effect::Bg, Effect::Alloc, Effect::IO, Effect::Block, Effect::Div>>>);
static_assert(!CtxMayDoze<Ctx<Bg, Row<Effect::Bg, Effect::Div>>>
              && !CtxMayDoze<Ctx<Bg, Row<Effect::Bg, Effect::Alloc>>>);
static_assert(!CtxMayDoze<Ctx<Bg, Row<Effect::Bg>>> && !CtxMayDoze<int>);

}  // namespace foundation::effects::detail::doze_right_checks
