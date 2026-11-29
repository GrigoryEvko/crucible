// NEGATIVE-COMPILE TEST.  This file must fail to compile.
//
// A SHARP all-reduce is background work.  The foreground context claims no
// effect, so the dispatch refuses it.  The context mint is deprecated as a
// stub, and the pragma keeps that warning out, so the context is the one
// reason this file does not compile.

#pragma GCC diagnostic ignored "-Wdeprecated-declarations"

#include <crucible/cntp/_wip/Sharp.h>
#include <fixy/Ctx.h>
#include <foundation/core/Keyed.h>

#include <utility>

namespace cog = crucible::cog;
namespace shp = crucible::cntp::_wip::sharp;

int main() {
    cog::CogIdentity sw{};
    sw.uuid = cog::Uuid{1, 2};
    sw.kind = cog::CogKind::NvSwitch;
    cog::NvSwitchTargetCaps caps{};
    caps.features.set(cog::SwitchFeature::Sharp);

    ::fixy::ColdInitCtx init{::foundation::effects::testing::init()};
    auto plan = shp::mint_sharp_fabric_plan(init, sw, caps,
                                            shp::admit_sharp_participant_count(8).expect("8 participants is positive"),
                                            true, true)
                    .expect("a SHARP switch makes a plan");
    shp::SharpContext context = shp::mint_sharp_context(init, plan).expect("the plan asks for the backend");

    ::foundation::core::FixedArray<float, 1> const input{1.0f};
    auto output = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<float, 1>);
    const crucible::NumericalRecipe recipe{};
    shp::SharpReducer reducer{std::move(context)};
    const ::fixy::HotFgCtx hot = ::foundation::effects::testing::foreground();
    return output.with_mut([&reducer, &hot, &input, &recipe, plan](auto run) noexcept -> int {
        auto result = reducer.allreduce_via_sharp(hot, input.view(), std::move(run), recipe,
                                                  shp::SharpRecipeLaws{.associative = true, .commutative = true}, plan);
        return result.is_ok() ? 0 : 1;
    });
}
